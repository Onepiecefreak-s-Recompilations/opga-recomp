#pragma once

#include <cstddef>
#include <span>

// The shader setups known in advance (runtime/src/initial_pipelines.bin, written by
// tools/make-pipeline-seed.mjs; it sits in src/ so the prebuilt runtime fingerprint covers it). Empty when the compiler
// has no #embed.
std::span<const unsigned char> InitialPipelines() noexcept;
