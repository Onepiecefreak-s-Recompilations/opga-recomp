#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <filesystem>
#include <thread>
#include <utility>
#include <vector>

#include "../internal.hpp"
#include "../io.hpp"
#include "../sqlite_utils.hpp"

#include <sqlite3.h>
#include <fmt/format.h>
#if defined(AURORA_CACHE_USE_ZSTD)
#include <zstd.h>
#endif
#define XXH_STATIC_LINKING_ONLY
#include <xxhash.h>

namespace aurora::webgpu {
static Module Log("aurora::gpu::cache");

static sqlite3* db;
static sqlite3_stmt* load_stmt;
static bool cache_broken;
static std::mutex cache_mutex;
static std::vector<XXH128_hash_t> cache_keys_used;

// Stores and prunes run on their own thread with their own connection. Dawn calls store_to_cache from the pipeline
// workers for every shader it compiles; compressing, committing and flushing there under cache_mutex made all workers
// wait for one disk flush after another while the render thread waited for the pipelines (WAL readers never wait for the
// writer, so lookups stay quick too).
struct PendingStore {
  XXH128_hash_t key;
  std::vector<uint8_t> value;
};
static std::vector<PendingStore> pending_stores; // cache_mutex
static std::vector<PendingStore> writing_stores; // cache_mutex; only the writer changes it
static bool prune_requested;                     // cache_mutex
static bool writer_stop;                         // cache_mutex
static std::condition_variable writer_cv;
static std::thread* writer_thread; // cache_mutex; not destroyed when the process ends without cache_shutdown
static sqlite3* writer_db;         // writer thread
static sqlite3_stmt* store_stmt;   // writer thread

constexpr int CACHE_SCHEMA = 2;
constexpr int BusyTimeoutMs = 2000;
// % of rows pruned to trigger a full VACUUM
constexpr uint64_t VacuumPrunePercentThreshold = 25;

static std::filesystem::path cache_path() { return io::fs_path_from_string(g_config.cachePath) / "dawn_cache.db"; }

static void init_abort() {
  cache_broken = true;
  sqlite3_close(db);
  db = nullptr;
}

static int check(int ret, sqlite3* database = db) {
  if (ret != SQLITE_OK) {
    Log.error("SQLite operation failed: {}", sqlite3_errmsg(database));
  }

  return ret;
}

static bool ensure_schema_up_to_date() {
  sqlite::Transaction tx(db, Log, true);

  if (!tx) {
    Log.error("Failed to open schema check transaction", sqlite3_errmsg(db));
    return false;
  }

  auto ret = sqlite::exec(db, "CREATE TABLE IF NOT EXISTS aurora_schema(value INTEGER);");

  if (ret != SQLITE_OK) {
    Log.error("Failed to create schema table: {}", sqlite3_errmsg(db));
    return false;
  }

  bool match = false;
  auto cmd = fmt::format("SELECT * FROM aurora_schema WHERE value = {}", CACHE_SCHEMA);
  ret = sqlite::exec(db, cmd.c_str(), [&match](int, char**, char**) { match = true; }, nullptr);

  if (ret != SQLITE_OK) {
    Log.error("Failed to check schema table: {}", sqlite3_errmsg(db));
    return false;
  }

  if (match) {
    return true;
  }

  cmd = fmt::format(
      R"(DROP TABLE IF EXISTS cache;
CREATE TABLE cache (
  key BLOB PRIMARY KEY NOT NULL,
  value BLOB NOT NULL,
  size INTEGER NOT NULL,
  compressed INTEGER NOT NULL
);
DELETE FROM aurora_schema;
INSERT INTO aurora_schema VALUES ({});)",
      CACHE_SCHEMA);
  ret = sqlite::exec(db, cmd.c_str());

  if (ret != SQLITE_OK) {
    Log.error("Failed to update schema: {}", sqlite3_errmsg(db));
    return false;
  }

  tx.commit();
  return true;
}

static bool cache_init_core() {
  Log.debug("SQLite version {}", sqlite3_libversion());

  std::string file = io::fs_path_to_string(cache_path());
  Log.debug("Using dawn cache at {}", file);
  auto ret = sqlite3_open(file.c_str(), &db);

  if (ret != SQLITE_OK) {
    Log.error("Failed to open database: {}", sqlite3_errmsg(db));
    return false;
  }

  // Do not pass sizes or shader blobs from a damaged database to Dawn.
  sqlite3_stmt* integrity = nullptr;
  bool healthy = sqlite3_prepare_v2(db, "PRAGMA quick_check", -1, &integrity, nullptr) == SQLITE_OK;

  if (healthy) {
    healthy = sqlite3_step(integrity) == SQLITE_ROW;
    const auto* message = healthy ? sqlite3_column_text(integrity, 0) : nullptr;
    healthy = message && std::strcmp(reinterpret_cast<const char*>(message), "ok") == 0;
  }

  sqlite3_finalize(integrity);

  if (!healthy) {
    Log.warn("Ignoring damaged shader cache; shaders will be compiled normally");
    return false;
  }

  // WAL mode + NORMAL = no need for disk syncs, consistent but not durable is fine.
  ret = sqlite::exec(db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");

  if (ret != SQLITE_OK) {
    Log.error("Failed to set pragmas: {}", sqlite3_errmsg(db));
    return false;
  }

  if (!ensure_schema_up_to_date()) {
    Log.error("Failed to validate schema");
    return false;
  }

  ret = sqlite3_prepare_v3(db, "SELECT value, size, compressed FROM cache WHERE key = ?", -1, SQLITE_PREPARE_PERSISTENT,
                           &load_stmt, nullptr);

  if (ret != SQLITE_OK) {
    Log.error("Failed to prepare statement: {}", sqlite3_errmsg(db));
    return false;
  }

  sqlite3_busy_timeout(db, BusyTimeoutMs);
  return true;
}

static std::optional<uint64_t> select_uint64(const char* sql) {
  sqlite3_stmt* stmt = nullptr;
  auto ret = sqlite3_prepare_v3(writer_db, sql, -1, 0, &stmt, nullptr);

  if (ret != SQLITE_OK) {
    Log.error("Failed to prepare statement '{}': {}", sql, sqlite3_errmsg(writer_db));
    return std::nullopt;
  }

  std::optional<uint64_t> result;
  ret = sqlite3_step(stmt);

  if (ret == SQLITE_ROW) {
    result = static_cast<uint64_t>(sqlite3_column_int64(stmt, 0));
  } else if (ret != SQLITE_DONE) {
    Log.error("Failed to execute statement '{}': {}", sql, sqlite3_errmsg(writer_db));
  }

  sqlite3_finalize(stmt);
  return result;
}

static bool fill_used_key_table(const std::vector<XXH128_hash_t>& usedKeys) {
  auto ret = sqlite::exec(writer_db,
                          "CREATE TEMP TABLE IF NOT EXISTS cache_keys_used ("
                          "key BLOB PRIMARY KEY NOT NULL"
                          ");"
                          "DELETE FROM cache_keys_used;");

  if (ret != SQLITE_OK) {
    Log.error("Failed to prepare dawn cache prune key table: {}", sqlite3_errmsg(writer_db));
    return false;
  }

  sqlite3_stmt* stmt = nullptr;
  ret = sqlite3_prepare_v3(writer_db, "INSERT OR IGNORE INTO cache_keys_used (key) VALUES (?)", -1, 0, &stmt, nullptr);

  if (ret != SQLITE_OK) {
    Log.error("Failed to prepare dawn cache prune key insert: {}", sqlite3_errmsg(writer_db));
    return false;
  }

  for (const auto& keyHash : usedKeys) {
    ret = sqlite3_bind_blob(stmt, 1, &keyHash, sizeof(keyHash), SQLITE_TRANSIENT);

    if (ret != SQLITE_OK) {
      Log.error("Failed to bind dawn cache prune key: {}", sqlite3_errmsg(writer_db));
      sqlite3_finalize(stmt);
      return false;
    }

    ret = sqlite3_step(stmt);

    if (ret != SQLITE_DONE) {
      Log.error("Failed to insert dawn cache prune key: {}", sqlite3_errmsg(writer_db));
      sqlite3_finalize(stmt);
      return false;
    }

    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);
  }

  sqlite3_finalize(stmt);
  return true;
}

static bool cache_init() {
  if (cache_broken) {
    return false;
  }

  if (db) {
    return true;
  }

  if (!cache_init_core()) {
    Log.error("SQLite DB init failed");
    init_abort();
    return false;
  }

  Log.debug("SQLite cache init succeeded");

  return true;
}

size_t load_from_cache(void const* key, size_t keySize, void* value, size_t valueSize, void*) {
  std::lock_guard lock(cache_mutex);

  if (!cache_init()) {
    return 0;
  }

  const auto keyHash = XXH128(key, keySize, 0);
  for (const auto* stores : {&pending_stores, &writing_stores}) {
    const auto it = std::find_if(stores->begin(), stores->end(),
                                 [&](const PendingStore& store) { return XXH128_isEqual(store.key, keyHash) != 0; });
    if (it != stores->end()) {
      if (value != nullptr && valueSize == it->value.size()) {
        std::memcpy(value, it->value.data(), valueSize);
      }
      return it->value.size();
    }
  }

  sqlite::Transaction tx(db, Log);

  if (!tx) {
    Log.error("Failed to open load transaction");
    return 0;
  }

  check(sqlite3_bind_blob(load_stmt, 1, &keyHash, sizeof(keyHash), SQLITE_TRANSIENT));

  const auto ret = sqlite3_step(load_stmt);
  size_t foundSize;
  bool loadSucceeded = false;

  if (ret == SQLITE_ROW) {
    // Hit
    const auto foundPtr = sqlite3_column_blob(load_stmt, 0);
    foundSize = sqlite3_column_int64(load_stmt, 1);
    const bool compressed = sqlite3_column_int(load_stmt, 2) != 0;
    const auto blobSize = sqlite3_column_bytes(load_stmt, 0);
    bool validEntry = foundPtr && foundSize > 0 && foundSize <= 256u * 1024u * 1024u;

    if (!compressed) {
      validEntry = validEntry && foundSize == static_cast<size_t>(blobSize);
    }
#if defined(AURORA_CACHE_USE_ZSTD)
    else {
      const auto decodedSize = ZSTD_getFrameContentSize(foundPtr, blobSize);
      validEntry = validEntry && decodedSize == foundSize;
    }
#else
    else {
      validEntry = false;
    }
#endif
    if (!validEntry) {
      Log.warn("Ignoring invalid shader cache entry");
      sqlite3_reset(load_stmt);
      return 0;
    }

    if (value && valueSize == foundSize) {
      loadSucceeded = true;

      if (compressed) {
#if defined(AURORA_CACHE_USE_ZSTD)
        const auto compSize = sqlite3_column_bytes(load_stmt, 0);
        const auto zstdRet = ZSTD_decompress(value, valueSize, foundPtr, compSize);

        if (ZSTD_isError(zstdRet)) {
          Log.error("zstd decompression error: {}", ZSTD_getErrorName(zstdRet));
          foundSize = 0;
          loadSucceeded = false;
        } else if (zstdRet != foundSize) {
          Log.error("zstd decompression size mismatch: expected {}, got {}", foundSize, zstdRet);
          foundSize = 0;
          loadSucceeded = false;
        }
#else
        Log.error("Cache entry is zstd-compressed but zstd support is disabled");
        foundSize = 0;
        loadSucceeded = false;
#endif
      } else {
        if (foundSize != 0 && !foundPtr) {
          Log.error("Cache entry is missing raw value data");
          foundSize = 0;
          loadSucceeded = false;
        } else if (foundSize != 0) {
          std::memcpy(value, foundPtr, foundSize);
        }
      }
    }
  } else if (ret == SQLITE_DONE) {
    // Miss
    foundSize = 0;
  } else {
    Log.error("Looking up cache key failed: {}", sqlite3_errmsg(db));
    sqlite3_reset(load_stmt);
    cache_broken = true;
    return 0;
  }

  check(sqlite3_reset(load_stmt));

  if (loadSucceeded) {
    cache_keys_used.push_back(keyHash);
  }

  return foundSize;
}

static bool open_writer() {
  const std::string file = io::fs_path_to_string(cache_path());
  if (sqlite3_open(file.c_str(), &writer_db) != SQLITE_OK) {
    Log.error("Failed to open database for writing: {}", sqlite3_errmsg(writer_db));
    return false;
  }
  sqlite3_busy_timeout(writer_db, BusyTimeoutMs);
  // journal_mode=WAL is stored in the file; synchronous is per connection.
  if (check(sqlite::exec(writer_db, "PRAGMA synchronous=NORMAL;"), writer_db) != SQLITE_OK) {
    return false;
  }
  return check(sqlite3_prepare_v3(writer_db,
                                  "REPLACE INTO cache (key, value, size, compressed) VALUES (?, ?, ?, ?)", -1,
                                  SQLITE_PREPARE_PERSISTENT, &store_stmt, nullptr),
               writer_db) == SQLITE_OK;
}

static void close_writer() {
  sqlite3_finalize(store_stmt);
  store_stmt = nullptr;
  sqlite3_close(writer_db);
  writer_db = nullptr;
}

static void write_stores(const std::vector<PendingStore>& stores) {
  sqlite::Transaction tx(writer_db, Log, true);

  if (!tx) {
    Log.error("Failed to open store transaction");
    return;
  }

#if defined(AURORA_CACHE_USE_ZSTD)
  std::vector<uint8_t> compressBuffer;
#endif
  for (const auto& store : stores) {
    const void* storedValue = store.value.data();
    sqlite3_uint64 storedValueSize = store.value.size();
    int compressed = 0;
#if defined(AURORA_CACHE_USE_ZSTD)
    compressBuffer.resize(std::max(compressBuffer.size(), ZSTD_compressBound(store.value.size())));
    const auto compressRet =
        ZSTD_compress(compressBuffer.data(), compressBuffer.size(), store.value.data(), store.value.size(), 0);

    if (ZSTD_isError(compressRet)) {
      Log.error("ZSTD compression error: {}", ZSTD_getErrorName(compressRet));
    } else if (compressRet < store.value.size()) {
      storedValue = compressBuffer.data();
      storedValueSize = compressRet;
      compressed = 1;
    }
#endif

    check(sqlite3_bind_blob64(store_stmt, 1, &store.key, sizeof(store.key), SQLITE_STATIC), writer_db);
    check(sqlite3_bind_blob64(store_stmt, 2, storedValue, storedValueSize, SQLITE_STATIC), writer_db);
    check(sqlite3_bind_int64(store_stmt, 3, static_cast<sqlite3_int64>(store.value.size())), writer_db);
    check(sqlite3_bind_int(store_stmt, 4, compressed), writer_db);

    const auto ret = sqlite3_step(store_stmt);
    if (ret != SQLITE_DONE) {
      Log.error("Failed to insert row: {}", sqlite3_errmsg(writer_db));
    }

    sqlite3_reset(store_stmt);
    sqlite3_clear_bindings(store_stmt);
    if (ret != SQLITE_DONE) {
      return;
    }
  }

  tx.commit();
}

static void prune_cache(const std::vector<XXH128_hash_t>& usedKeys) {
  if (usedKeys.empty()) {
    Log.warn("Skipping Dawn cache prune because no cache keys were used");
    return;
  }

  uint64_t totalRows = 0;
  sqlite3_int64 deletedRows = 0;
  {
    sqlite::Transaction tx(writer_db, Log, true);

    if (!tx) {
      Log.error("Failed to open dawn cache prune transaction");
      return;
    }

    if (!fill_used_key_table(usedKeys)) {
      return;
    }

    const auto totalRowsResult = select_uint64("SELECT COUNT(*) FROM cache");

    if (!totalRowsResult) {
      return;
    }

    totalRows = *totalRowsResult;

    const auto ret = sqlite::exec(writer_db,
                                  "DELETE FROM cache "
                                  "WHERE NOT EXISTS ("
                                  "  SELECT 1 FROM cache_keys_used WHERE cache_keys_used.key = cache.key"
                                  ")");

    if (ret != SQLITE_OK) {
      Log.error("Failed to prune dawn cache rows: {}", sqlite3_errmsg(writer_db));
      return;
    }

    deletedRows = sqlite3_changes64(writer_db);

    tx.commit();
  }

  if (deletedRows == 0) {
    Log.debug("Dawn cache prune completed; no stale entries found");
    return;
  }

  Log.info("Pruned {} stale Dawn cache entries", deletedRows);

  // VACUUM if we removed at least 25% of the rows
  if (totalRows != 0 && static_cast<uint64_t>(deletedRows) * 100ull >= totalRows * VacuumPrunePercentThreshold) {
    if (const auto ret = sqlite::exec(writer_db, "VACUUM;"); ret != SQLITE_OK) {
      Log.warn("Failed to vacuum dawn cache after pruning: {}", sqlite3_errmsg(writer_db));
      return;
    }
  }

  if (const auto ret = sqlite::exec(writer_db, "PRAGMA wal_checkpoint(TRUNCATE);"); ret != SQLITE_OK) {
    Log.warn("Failed to checkpoint dawn cache WAL: {}", sqlite3_errmsg(writer_db));
  }
}

static void cache_writer() {
  const bool ready = open_writer();
  std::unique_lock lock(cache_mutex);
  for (;;) {
    writer_cv.wait(lock, [] { return writer_stop || prune_requested || !pending_stores.empty(); });
    if (!pending_stores.empty()) {
      writing_stores = std::exchange(pending_stores, {});
      lock.unlock();
      if (ready) {
        write_stores(writing_stores);
      }
      lock.lock();
      writing_stores.clear();
    } else if (prune_requested) {
      prune_requested = false;
      if (writer_stop) {
        continue;
      }
      const auto usedKeys = cache_keys_used;
      lock.unlock();
      if (ready) {
        prune_cache(usedKeys);
      }
      lock.lock();
    } else {
      break;
    }
  }
  lock.unlock();
  close_writer();
}

static void start_writer_locked() {
  if (writer_thread == nullptr) {
    writer_stop = false;
    writer_thread = new std::thread(cache_writer);
  }
}

void store_to_cache(void const* key, size_t keySize, void const* value, size_t valueSize, void*) {
  const auto* bytes = static_cast<const uint8_t*>(value);
  PendingStore store{.key = XXH128(key, keySize, 0), .value = {bytes, bytes + valueSize}};
  {
    std::lock_guard lock(cache_mutex);

    if (!cache_init()) {
      return;
    }

    cache_keys_used.push_back(store.key);
    pending_stores.push_back(std::move(store));
    start_writer_locked();
  }
  writer_cv.notify_one();
}

void cache_prune() {
  {
    std::lock_guard lock(cache_mutex);

    if (!cache_init()) {
      return;
    }

    prune_requested = true;
    start_writer_locked();
  }
  writer_cv.notify_one();
}

void cache_shutdown() {
  std::thread* writer = nullptr;
  {
    std::lock_guard lock(cache_mutex);
    writer_stop = true;
    writer = std::exchange(writer_thread, nullptr);
  }
  if (writer != nullptr) {
    writer_cv.notify_one();
    writer->join();
    delete writer;
  }
  cache_keys_used.clear();

  if (load_stmt != nullptr) {
    check(sqlite3_finalize(load_stmt));
    load_stmt = nullptr;
  }

  if (db != nullptr) {
    check(sqlite3_close(db));
    db = nullptr;
  }
}

} // namespace aurora::webgpu
