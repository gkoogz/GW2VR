#pragma once
#include "Snapshot.h"
#include "SurfaceMesh.h"

namespace vr {
// Worker-thread diagnostic. All draws must belong to the same camera frame.
// The report is aggregate only. An optional transient mesh is replaced on
// every call. Its part indices refer to this exact batch, including rejects.
// A walking capture needs the verified clip transforms, while the
// diagnostic also renders two test eyes and returns an expanded triangle list.
enum class ReplayPurpose { Diagnostic, DepthFit };
std::string replaySnapshots(const std::vector<Snapshot>& batch, SurfaceMesh* mesh = nullptr,
                            ReplayPurpose purpose = ReplayPurpose::Diagnostic,
                            ClipSource* commonProjection = nullptr);
}
