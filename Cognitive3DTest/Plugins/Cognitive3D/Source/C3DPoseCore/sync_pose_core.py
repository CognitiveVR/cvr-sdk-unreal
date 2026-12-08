"""Copy the pose stream's portable C++ core from c3d-sdk-ros2 into this module.

The encoder, the upload queue and the manifest checks are not Unreal code: they are copied,
unchanged except for the patches below, from one pinned commit of c3d-sdk-ros2's `core/`.
Fix bugs there, then run this again; never edit the copied files by hand.

    python sync_pose_core.py <path to c3d-sdk-ros2 clone> <commit or branch>

The commit is resolved to a full hash and recorded in VERSION. Every patch must apply exactly
once; when one no longer matches, the script stops and copies nothing, so that a change
upstream is looked at rather than silently skipped.
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

# (path in c3d-sdk-ros2, path in this module)
FILES = [
    ("core/include/c3d/types.hpp", "Public/c3d/types.hpp"),
    ("core/include/c3d/pose.hpp", "Public/c3d/pose.hpp"),
    ("core/include/c3d/pose_manifest.hpp", "Public/c3d/pose_manifest.hpp"),
    ("core/src/pose_queue.hpp", "Public/pose_queue.hpp"),
    ("core/src/util.hpp", "Private/util.hpp"),
    ("core/src/util.cpp", "Private/util.cpp"),
    ("core/src/types.cpp", "Private/types.cpp"),
    ("core/src/pose_block.cpp", "Private/pose_block.cpp"),
    ("core/src/pose_queue.cpp", "Private/pose_queue.cpp"),
    ("core/src/pose_manifest.cpp", "Private/pose_manifest.cpp"),
]

# Unreal builds each module as its own DLL in the editor, so the entry points Cognitive3D calls
# are exported with the macro UnrealBuildTool defines for this module. Outside Unreal it is empty.
EXPORT_PREAMBLE = """#pragma once

// C3D (sync_pose_core.py): exported from the C3DPoseCore module. UnrealBuildTool defines
// C3DPOSECORE_API as DLLEXPORT or DLLIMPORT, which come from Unreal's platform headers, and
// this module's files include none: define them as those headers do (an identical redefinition
// is allowed). The exported classes hold standard-library members; every module of one build
// shares the same C runtime.
#ifndef DLLEXPORT
#if defined(_WIN32)
#define DLLEXPORT __declspec(dllexport)
#define DLLIMPORT __declspec(dllimport)
#else
#define DLLEXPORT __attribute__((visibility("default")))
#define DLLIMPORT __attribute__((visibility("default")))
#endif
#endif
#ifndef C3DPOSECORE_API
#define C3DPOSECORE_API
#endif
#if defined(_MSC_VER)
#pragma warning(disable : 4251)
#endif
"""

# (module path, old text, new text). Every entry must match exactly once.
PATCHES = [
    ("Public/c3d/pose.hpp", "#pragma once\n", EXPORT_PREAMBLE),
    ("Public/c3d/pose.hpp", "\nclass BlockEncoder {", "\nclass C3DPOSECORE_API BlockEncoder {"),
    ("Public/c3d/pose.hpp", "\nstd::int32_t MaxSamplesPerBlock(",
     "\nC3DPOSECORE_API std::int32_t MaxSamplesPerBlock("),
    ("Public/c3d/pose_manifest.hpp", "\nstd::string ManifestProblem(",
     "\nC3DPOSECORE_API std::string ManifestProblem("),
    ("Public/pose_queue.hpp", "#pragma once\n", EXPORT_PREAMBLE),
    ("Public/pose_queue.hpp", "\nclass UploadQueue {", "\nclass C3DPOSECORE_API UploadQueue {"),
    ("Public/pose_queue.hpp", "\nconst char* FlushReason(",
     "\nC3DPOSECORE_API const char* FlushReason("),
    # A portability fix to send upstream: MSVC has no __int128. Delete once c3d-sdk-ros2 has it.
    (
        "Private/pose_block.cpp",
        """// Rule 5, later samples: negate when the integer dot product with the previous chosen
// sample is negative; a tie keeps the captured sign. 128-bit, because four products of
// int32 values can pass int64.
bool DotIsNegative(const Vals& a, const Vals& b) {
  __extension__ typedef __int128 Wide;
  Wide d = 0;
  for (int c = 0; c < 4; ++c) d += static_cast<Wide>(a[c]) * static_cast<Wide>(b[c]);
  return d < 0;
}""",
        """// Rule 5, later samples: negate when the integer dot product with the previous chosen
// sample is negative; a tie keeps the captured sign. Four products of int32 values can
// pass int64, and MSVC has no 128-bit integer, so the sum is kept exactly in two parts:
// each product splits into floor(p / 2^32) and its low 32 bits, and the sum is negative
// exactly when the high parts plus the carry out of the low parts are.
bool DotIsNegative(const Vals& a, const Vals& b) {
  std::int64_t high = 0;
  std::int64_t low = 0;
  for (int c = 0; c < 4; ++c) {
    const std::int64_t p = a[c] * b[c];  // |p| <= 2^62: the values are int32, or one negated
    high += p >> 32;                     // arithmetic shift: floor(p / 2^32)
    low += p & 0xFFFFFFFF;               // 0 .. 2^32 - 1, four of them fit easily
  }
  return high + (low >> 32) < 0;
}""",
    ),
]

HEADER = (
    "// Copied from c3d-sdk-ros2 {src} at {commit} by sync_pose_core.py. Do not edit here.\n"
)


def git(repo, *args):
    return subprocess.run(
        ["git", "-C", repo, *args], check=True, capture_output=True
    ).stdout


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    repo, ref = sys.argv[1], sys.argv[2]
    commit = git(repo, "rev-parse", "--verify", ref + "^{commit}").decode().strip()

    out = {}
    for src, dst in FILES:
        text = git(repo, "show", "%s:%s" % (commit, src)).decode("utf-8")
        out[dst] = HEADER.format(src=src, commit=commit) + text.replace("\r\n", "\n")
    for dst, old, new in PATCHES:
        count = out[dst].count(old)
        if count != 1:
            sys.exit("patch for %s matches %d times, expected 1: check upstream" % (dst, count))
        out[dst] = out[dst].replace(old, new)

    for dst, text in out.items():
        path = os.path.join(HERE, dst)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    with open(os.path.join(HERE, "VERSION"), "w", encoding="utf-8", newline="\n") as f:
        f.write("c3d-sdk-ros2 %s (%s)\n" % (commit, ref))
    print("copied %d files from %s" % (len(out), commit))


if __name__ == "__main__":
    main()
