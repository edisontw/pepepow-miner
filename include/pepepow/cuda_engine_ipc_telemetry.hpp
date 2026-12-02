#pragma once

#include <cstdint>

namespace pepepow::cuda_engine_ipc {

// Optional persistent-child timing payloads. Presence means the boundary was
// measured; omitted payloads/fields stay unavailable instead of becoming zero.
struct PersistentCudaStartupTimings final {
  std::uint64_t device_discovery_wall_us = 0;
  std::uint64_t context_init_wall_us = 0;
  std::uint64_t device_buffer_allocation_wall_us = 0;
  std::uint64_t event_creation_wall_us = 0;
};

struct PersistentCudaRequestTimings final {
  bool matrix_cache_hit = false;
  std::uint64_t job_prepare_wall_us = 0;
  std::uint64_t matrix_prepare_cuda_event_us = 0;
  std::uint64_t gpu_kernel_cuda_event_us = 0;
  std::uint64_t host_to_device_wall_us = 0;
  std::uint64_t device_to_host_wall_us = 0;
  std::uint64_t helper_cpu_candidate_recheck_wall_us = 0;
  std::uint64_t helper_verified_candidate_count = 0;
};

struct PersistentCudaTeardownTimings final {
  std::uint64_t device_buffer_cleanup_wall_us = 0;
  std::uint64_t cuda_event_cleanup_wall_us = 0;
};

// Parent-observed boundaries. The terminal-frame receive wait includes child
// scheduling and CUDA work; it is deliberately not named as IPC-only latency.
struct PersistentCudaIpcTimings final {
  std::uint64_t request_frame_send_wall_us = 0;
  std::uint64_t terminal_frame_receive_wait_wall_us = 0;
  std::uint64_t response_decode_wall_us = 0;
};

}  // namespace pepepow::cuda_engine_ipc
