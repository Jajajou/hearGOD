#include "hearGOD/tracking_controller.h"
#include "hearGOD/head_rotation.h"
#include <cmath>

namespace hearGOD {

bool TrackingController::update()
{
    if (!tracker_.isReceiving() || !sofa_.isLoaded() || !engine_) return false;

    HeadPose pose = tracker_.getPose();

    if (everApplied_) {
        float d = std::max({ std::fabs(pose.yaw   - applied_.yaw),
                             std::fabs(pose.pitch - applied_.pitch),
                             std::fabs(pose.roll  - applied_.roll) });
        if (d < thresholdDeg_) return false;
    }
    if (engine_->isCrossfading()) return false;  // let previous fade finish

    bool pushedAny = false;
    for (const auto& info : SPEAKER_TABLE) {
        if (info.isLFE) continue;

        SpeakerPosition rotated = rotateByHead(info.position,
                                               pose.yaw, pose.pitch, pose.roll);
        auto hrir = sofa_.getNearestHRIR(rotated.azimuth, rotated.elevation);
        if (!hrir) continue;

        bool ok;
        if (dfe_ && dfe_->isReady()) {
            auto compL = dfe_->apply(hrir->left.data(),  hrir->irLength);
            auto compR = dfe_->apply(hrir->right.data(), hrir->irLength);
            ok = engine_->loadHRIRPending(info.channel, compL.data(), compR.data(), hrir->irLength);
        } else {
            ok = engine_->loadHRIRPending(info.channel, hrir->left.data(), hrir->right.data(),
                                          hrir->irLength);
        }
        if (ok) pushedAny = true;
    }

    if (pushedAny) {
        applied_ = pose;
        everApplied_ = true;
    }
    return pushedAny;
}

} // namespace hearGOD
