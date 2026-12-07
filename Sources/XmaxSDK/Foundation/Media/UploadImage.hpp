#pragma once
#include "Foundation/Common.hpp"

namespace xmax::detail {

/** Decode one local file or borrowed byte buffer and produce an upright, opaque JPEG. */
std::string encode_upload_jpeg(const char* path, const uint8_t* data, size_t length, const Cancel& cancel);

} // namespace xmax::detail
