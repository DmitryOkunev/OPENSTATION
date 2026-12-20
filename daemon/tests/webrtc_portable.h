#pragma once

// Keep native word size and byte ordering, but avoid runtime dispatch
// to the SSE/AVX kernels absent from the bundled WebRTC source tree.
#include "rtc_base/system/arch.h"
#undef WEBRTC_ARCH_X86_FAMILY
