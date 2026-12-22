#include "pipeline_seed.h"

#if defined(__has_embed)
#if __has_embed("initial_pipelines.bin")
#define OPGA_HAS_PIPELINE_SEED 1
#endif
#endif

#if defined(OPGA_HAS_PIPELINE_SEED)
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc23-extensions"
#endif
namespace {
constexpr unsigned char kInitialPipelines[] = {
#embed "initial_pipelines.bin"
};
} // namespace

std::span<const unsigned char> InitialPipelines() noexcept { return kInitialPipelines; }
#else
std::span<const unsigned char> InitialPipelines() noexcept { return {}; }
#endif
