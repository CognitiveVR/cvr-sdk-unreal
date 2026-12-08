/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

#include "C3DPoseEnvelope.h"

#include <cstring>

namespace c3d {
namespace pose {
namespace {

// Struct sizes (data words, pointer words) and field offsets of pose_payload.capnp, as the
// Cap'n Proto compiler lays them out. Offsets are in bytes from the start of the data section,
// or pointer indexes.
namespace layout {
// PosePayload: 4 / 7
constexpr int kPayloadData = 4, kPayloadPtrs = 7;
constexpr int kSceneVersion = 0, kPart = 4, kSessionStartMs = 8, kStartUs = 16, kEndUs = 24;
constexpr int kPUserId = 0, kPSessionId = 1, kPSceneId = 2, kPFormatVersion = 3, kPSdkVersion = 4,
              kPManifests = 5, kPBlocks = 6;
// ObjectManifest: 1 / 8
constexpr int kManifestData = 1, kManifestPtrs = 8;
constexpr int kFirstSeq = 0;
constexpr int kMManifestId = 0, kMName = 1, kMMesh = 2, kMFileType = 3, kMRigging = 4, kMJoints = 5,
              kMRoot = 6, kMProperties = 7;
// Joint: 1 / 2
constexpr int kJointData = 1, kJointPtrs = 2;
constexpr int kJ = 0;
constexpr int kJMeshName = 0, kJProperties = 1;
// Property: 2 / 2. The union's discriminant is the u16 at byte 0: str = 0, num = 1, bool = 2.
constexpr int kPropertyData = 2, kPropertyPtrs = 2;
constexpr int kDiscriminant = 0, kNum = 8, kBoolByte = 8;
constexpr int kPrKey = 0, kPrStr = 1;
// Block: 3 / 2
constexpr int kBlockData = 3, kBlockPtrs = 2;
constexpr int kBStartUs = 0, kSampleCount = 8, kResetBeforeByte = 12, kSeq = 16;
constexpr int kBManifestId = 0, kBData = 1;
}  // namespace layout

// A single-segment message under construction. Every object is appended after the one that
// points to it, so every pointer offset is >= 0.
class Builder {
 public:
  // A struct in the segment: its first word, and its data size so pointers can be found.
  struct Struct {
    std::size_t word = 0;
    int data_words = 0;
  };

  Struct Root(int data_words, int ptr_words) {
    Alloc(1);  // the root pointer
    Struct s{Alloc(data_words + ptr_words), data_words};
    StructPointer(0, s.word, data_words, ptr_words);
    return s;
  }

  void U32(const Struct& s, int byte, std::uint32_t v) { Put(s.word * 8 + byte, v, 4); }
  void U64(const Struct& s, int byte, std::uint64_t v) { Put(s.word * 8 + byte, v, 8); }
  void U16(const Struct& s, int byte, std::uint16_t v) { Put(s.word * 8 + byte, v, 2); }
  void Bit(const Struct& s, int byte, int bit, bool v) {
    if (v) bytes_[s.word * 8 + byte] |= static_cast<std::uint8_t>(1u << bit);
  }
  void F64(const Struct& s, int byte, double v) {
    std::uint64_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    U64(s, byte, bits);
  }

  // Text: UTF-8 with a NUL, counted in the length. "" stays a null pointer, which reads as "".
  void Text(const Struct& s, int ptr, const std::string& text) {
    if (text.empty()) return;
    Bytes(PtrWord(s, ptr), text.data(), text.size(), text.size() + 1);
  }

  // Data: the bytes, no NUL. Empty is still a list of 0 bytes, not a null pointer.
  void Data(const Struct& s, int ptr, const std::string& data) {
    Bytes(PtrWord(s, ptr), data.data(), data.size(), data.size());
  }

  // A list of `count` structs (an inline-composite list) at pointer `ptr`; returns element i's
  // position through At(). Count 0 leaves the pointer null, which reads as an empty list.
  struct List {
    std::size_t first = 0;
    int data_words = 0;
    int ptr_words = 0;
    Struct At(std::size_t i) const {
      return Struct{first + i * static_cast<std::size_t>(data_words + ptr_words), data_words};
    }
  };
  List StructList(const Struct& s, int ptr, std::size_t count, int data_words, int ptr_words) {
    List list{0, data_words, ptr_words};
    if (count == 0) return list;
    const std::size_t per = static_cast<std::size_t>(data_words + ptr_words);
    const std::size_t tag = Alloc(1 + count * per);
    // The tag word is a struct pointer whose offset field holds the element count.
    Put(tag * 8, (static_cast<std::uint64_t>(count) & 0x3FFFFFFF) << 2 |
                     static_cast<std::uint64_t>(data_words) << 32 |
                     static_cast<std::uint64_t>(ptr_words) << 48,
        8);
    // Element size 7 (inline composite); the count is the words after the tag.
    ListPointer(PtrWord(s, ptr), tag, 7, count * per);
    list.first = tag + 1;
    return list;
  }

  // Packed serialization of the single-segment message (segment table included).
  std::vector<std::uint8_t> Packed() const {
    std::vector<std::uint8_t> msg(8 + bytes_.size(), 0);
    const auto words = static_cast<std::uint32_t>(bytes_.size() / 8);
    // Segment table: (segment count - 1) = 0, then segment 0's size in words.
    for (int i = 0; i < 4; ++i) msg[4 + i] = static_cast<std::uint8_t>(words >> (8 * i));
    std::memcpy(msg.data() + 8, bytes_.data(), bytes_.size());
    return Pack(msg);
  }

 private:
  std::size_t Alloc(std::size_t words) {
    const std::size_t first = bytes_.size() / 8;
    bytes_.resize(bytes_.size() + words * 8, 0);
    return first;
  }

  void Put(std::size_t at, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i) bytes_[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
  }

  static std::size_t PtrWord(const Struct& s, int ptr) {
    return s.word + static_cast<std::size_t>(s.data_words) + static_cast<std::size_t>(ptr);
  }

  void StructPointer(std::size_t at, std::size_t target, int data_words, int ptr_words) {
    const std::uint64_t offset = static_cast<std::uint64_t>(target - (at + 1));
    Put(at * 8, (offset & 0x3FFFFFFF) << 2 | static_cast<std::uint64_t>(data_words) << 32 |
                    static_cast<std::uint64_t>(ptr_words) << 48,
        8);
  }

  void ListPointer(std::size_t at, std::size_t target, int element_size, std::size_t count) {
    const std::uint64_t offset = static_cast<std::uint64_t>(target - (at + 1));
    Put(at * 8, 1 | (offset & 0x3FFFFFFF) << 2 | static_cast<std::uint64_t>(element_size) << 32 |
                    (static_cast<std::uint64_t>(count) & 0x1FFFFFFF) << 35,
        8);
  }

  // A byte list (element size 2) of `count` elements whose first `n` are `data`.
  void Bytes(std::size_t at, const char* data, std::size_t n, std::size_t count) {
    const std::size_t first = Alloc((count + 7) / 8);
    if (n > 0) std::memcpy(bytes_.data() + first * 8, data, n);
    ListPointer(at, first, 2, count);
  }

  // Cap'n Proto packing: each word becomes a tag byte (bit k set = byte k is non-zero) and its
  // non-zero bytes. Tag 0x00 is followed by the count of further all-zero words; tag 0xFF by
  // the count of words copied raw after it, which are the following words with at most one
  // zero byte (packing them would not save anything), as the reference packer does.
  static std::vector<std::uint8_t> Pack(const std::vector<std::uint8_t>& msg) {
    const std::size_t words = msg.size() / 8;
    std::vector<std::uint8_t> out;
    out.reserve(msg.size() + msg.size() / 64 + 16);
    auto zeros = [&](std::size_t w) {
      int z = 0;
      for (int k = 0; k < 8; ++k) z += msg[w * 8 + k] == 0;
      return z;
    };
    std::size_t w = 0;
    while (w < words) {
      std::uint8_t tag = 0;
      for (int k = 0; k < 8; ++k) {
        if (msg[w * 8 + k] != 0) tag |= static_cast<std::uint8_t>(1u << k);
      }
      out.push_back(tag);
      if (tag == 0x00) {
        std::size_t run = 0;
        while (w + 1 + run < words && run < 255 && zeros(w + 1 + run) == 8) ++run;
        out.push_back(static_cast<std::uint8_t>(run));
        w += 1 + run;
        continue;
      }
      for (int k = 0; k < 8; ++k) {
        if (msg[w * 8 + k] != 0) out.push_back(msg[w * 8 + k]);
      }
      if (tag == 0xFF) {
        std::size_t run = 0;
        while (w + 1 + run < words && run < 255 && zeros(w + 1 + run) <= 1) ++run;
        out.push_back(static_cast<std::uint8_t>(run));
        out.insert(out.end(), msg.begin() + static_cast<std::ptrdiff_t>((w + 1) * 8),
                   msg.begin() + static_cast<std::ptrdiff_t>((w + 1 + run) * 8));
        w += run;
      }
      ++w;
    }
    return out;
  }

  std::vector<std::uint8_t> bytes_;
};

void WriteProperties(Builder& b, const Builder::Struct& owner, int ptr, const Properties& props) {
  using namespace layout;
  const Builder::List list =
      b.StructList(owner, ptr, props.size(), kPropertyData, kPropertyPtrs);
  for (std::size_t i = 0; i < props.size(); ++i) {
    const Builder::Struct p = list.At(i);
    const PropertyValue& v = props[i].second;
    b.Text(p, kPrKey, props[i].first);
    switch (v.kind()) {
      case PropertyValue::Kind::kString:
        b.U16(p, kDiscriminant, 0);
        b.Text(p, kPrStr, v.as_string());
        break;
      case PropertyValue::Kind::kDouble:
        b.U16(p, kDiscriminant, 1);
        b.F64(p, kNum, v.as_double());
        break;
      case PropertyValue::Kind::kInt:
        b.U16(p, kDiscriminant, 1);
        b.F64(p, kNum, static_cast<double>(v.as_int()));
        break;
      case PropertyValue::Kind::kBool:
        b.U16(p, kDiscriminant, 2);
        b.Bit(p, kBoolByte, 0, v.as_bool());
        break;
    }
  }
}

}  // namespace

std::vector<std::uint8_t> WriteEnvelope(const EnvelopeHeader& header,
                                        const std::vector<ManifestSend>& manifests,
                                        const Send& send) {
  using namespace layout;
  Builder b;
  const Builder::Struct root = b.Root(kPayloadData, kPayloadPtrs);
  b.U32(root, kSceneVersion, header.scene_version);
  b.U32(root, kPart, send.part);
  b.U64(root, kSessionStartMs, header.session_start_ms);
  b.U64(root, kStartUs, static_cast<std::uint64_t>(send.start_us));
  b.U64(root, kEndUs, static_cast<std::uint64_t>(send.end_us));
  b.Text(root, kPUserId, header.user_id);
  b.Text(root, kPSessionId, header.session_id);
  b.Text(root, kPSceneId, header.scene_id);
  b.Text(root, kPFormatVersion, kEnvelopeFormatVersion);
  b.Text(root, kPSdkVersion, header.sdk_version);

  const Builder::List mlist =
      b.StructList(root, kPManifests, manifests.size(), kManifestData, kManifestPtrs);
  for (std::size_t i = 0; i < manifests.size(); ++i) {
    const Manifest& m = manifests[i].manifest;
    const Builder::Struct e = mlist.At(i);
    b.U32(e, kFirstSeq, manifests[i].first_seq);
    b.Text(e, kMManifestId, m.manifest_id);
    b.Text(e, kMName, m.name);
    b.Text(e, kMMesh, m.mesh);
    b.Text(e, kMFileType, m.file_type);
    b.Text(e, kMRigging, m.rigging_mapping_type);
    b.Text(e, kMRoot, m.root);
    const Builder::List jlist = b.StructList(e, kMJoints, m.joints.size(), kJointData, kJointPtrs);
    for (std::size_t j = 0; j < m.joints.size(); ++j) {
      const Builder::Struct joint = jlist.At(j);
      b.U32(joint, kJ, static_cast<std::uint32_t>(j));
      b.Text(joint, kJMeshName, m.joints[j].mesh_name);
      WriteProperties(b, joint, kJProperties, m.joints[j].properties);
    }
    WriteProperties(b, e, kMProperties, m.properties);
  }

  const Builder::List blist =
      b.StructList(root, kPBlocks, send.blocks.size(), kBlockData, kBlockPtrs);
  for (std::size_t i = 0; i < send.blocks.size(); ++i) {
    const QueuedBlock& q = send.blocks[i];
    const Builder::Struct e = blist.At(i);
    b.U64(e, kBStartUs, static_cast<std::uint64_t>(q.start_us));
    b.U32(e, kSampleCount, static_cast<std::uint32_t>(q.sample_count));
    b.Bit(e, kResetBeforeByte, 0, q.reset_before);
    b.U32(e, kSeq, static_cast<std::uint32_t>(q.seq));
    b.Text(e, kBManifestId, q.manifest_id);
    b.Data(e, kBData, q.data);
  }
  return b.Packed();
}

}  // namespace pose
}  // namespace c3d
