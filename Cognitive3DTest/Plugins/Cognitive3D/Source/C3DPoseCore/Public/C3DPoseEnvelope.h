/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

// The pose stream's upload envelope: one PosePayload (c3d-stream-formatter
// c3d_stream_formatter/pose/capnp/pose_payload.capnp), written by hand as a single-segment,
// packed Cap'n Proto message, which is what POST /v0/pose takes.
//
// Not the Cap'n Proto library: it needs C++ exceptions, and it would be one more library to
// build for every platform. Only the writer is here, and only what the schema needs: structs,
// Text, Data and struct lists. Plain C++ like the rest of this module, so it can be checked
// outside the engine.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "c3d/pose_manifest.hpp"
#include "pose_queue.hpp"

namespace c3d {
namespace pose {

// The envelope's header fields: the same on every part of a session, except the scene, which
// is the scene the part's data was recorded in (never the scene current at send time). Text is
// UTF-8.
struct EnvelopeHeader {
  std::string user_id;     // the device id
  std::string session_id;  // "<epochSeconds>_<deviceId>"
  std::string scene_id;
  std::uint32_t scene_version = 0;
  std::uint64_t session_start_ms = 0;
  std::string sdk_version;
};

// One manifest entry and the firstSeq of this send (the object's BlockEncoder::first_seq()
// when the send was made).
struct ManifestSend {
  Manifest manifest;
  std::uint32_t first_seq = 0;
};

// The envelope's own format version, "1.0": not the block format's version.
constexpr const char* kEnvelopeFormatVersion = "1.0";

// One part as packed Cap'n Proto bytes: `send`'s part number, blocks, startUs and endUs, and
// `manifests` (empty on a block part; on a manifest part, the entries it carries). Manifest
// and joint properties are written; a property whose value is an int is written as a number.
C3DPOSECORE_API std::vector<std::uint8_t> WriteEnvelope(const EnvelopeHeader& header,
                                                        const std::vector<ManifestSend>& manifests,
                                                        const Send& send);

}  // namespace pose
}  // namespace c3d
