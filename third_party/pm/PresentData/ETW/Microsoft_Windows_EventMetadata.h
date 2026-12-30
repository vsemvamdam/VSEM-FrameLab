// Copyright (C) 2017-2024 Intel Corporation
// SPDX-License-Identifier: MIT
#pragma once

namespace Microsoft_Windows_EventMetadata {

struct __declspec(uuid("{bbccf6c1-6cd1-48C4-80ff-839482e37671}")) GUID_STRUCT;
static const auto GUID = ::GUID{0xbbccf6c1,0x6cd1,0x48c4,{0x80,0xff,0x83,0x94,0x82,0xe3,0x76,0x71}};

// Event descriptors:
#define EVENT_DESCRIPTOR_DECL(name_, id_, version_, channel_, level_, opcode_, task_, keyword_) struct name_ { \
    inline static uint16_t const Id      = id_; \
    inline static uint8_t  const Version = version_; \
    inline static uint8_t  const Channel = channel_; \
    inline static uint8_t  const Level   = level_; \
    inline static uint8_t  const Opcode  = opcode_; \
    inline static uint16_t const Task    = task_; \
    inline static uint64_t const Keyword = keyword_; \
};

EVENT_DESCRIPTOR_DECL(EventInfo, 0x0000, 0x00, 0x00, 0x00, 0x20, 0x0000, 0x0000000000000000)

#undef EVENT_DESCRIPTOR_DECL

}
