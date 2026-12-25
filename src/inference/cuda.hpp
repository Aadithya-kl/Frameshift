#pragma once

#include <cuda_runtime.h>

#include <stdexcept>
#include <string>

#define FS_CUDA(call)                                                                                   \
    do {                                                                                                \
        if (const cudaError_t status_ = (call); status_ != cudaSuccess)                                 \
            throw std::runtime_error(std::string(#call) + ": " + cudaGetErrorString(status_));          \
    } while (0)

namespace frameshift {

// Must run before the first CUDA call that creates the context.
inline void select_device(bool blocking_sync) {
    FS_CUDA(cudaSetDevice(0));
    FS_CUDA(cudaSetDeviceFlags(blocking_sync ? cudaDeviceScheduleBlockingSync : cudaDeviceScheduleSpin));
}

}  // namespace frameshift
