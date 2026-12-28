// Which storage channel a lens records under.
//
// This is a number recovered from firmware and confirmed against hardware, not
// one that can be reasoned out from the live channel: a CW500's second lens
// streams as channel 1 and records as channel 10. Getting it wrong is silent --
// a channel the camera does not record to has an empty index, so the card reads
// as empty rather than as misaddressed -- which is exactly how this went
// unnoticed. Hence a test that pins the constant.

#include <cassert>

#include "config/Config.h"

int main() {
    using xv::isC301;
    using xv::isC701;
    using xv::isDualLens;
    using xv::hasMotor;
    using xv::isC500;
    using xv::sdRecordingChannel;
    using xv::supportsSdPlayback;

    // Single-lens models have one channel whatever the tile says.
    assert(sdRecordingChannel("isa.camera.hlc8a", "") == 0);
    assert(sdRecordingChannel("isa.camera.hlc8a", "0") == 0);
    assert(sdRecordingChannel("isa.camera.hlc8a", "1") == 0);
    assert(sdRecordingChannel("mxiang.camera.moc001", "1") == 0);

    // The C301 is single-lens and files everything under storage channel 0,
    // which is the channel its diagnostic catalogue came back on.
    assert(isC301("mxiang.camera.c301"));
    assert(!isC301("mxiang.camera.c302"));
    assert(!isDualLens("mxiang.camera.c301"));
    assert(sdRecordingChannel("mxiang.camera.c301", "") == 0);
    assert(sdRecordingChannel("mxiang.camera.c301", "1") == 0);
    assert(supportsSdPlayback("mxiang.camera.c301"));
    // The gate is still a list: a similarly named model must not inherit it.
    assert(!supportsSdPlayback("mxiang.camera.c300"));
    assert(!supportsSdPlayback("mxiang.camera.c302"));

    // The C701 is a different vendor family and a 4K sensor, but the same
    // single-lens channel-0 storage layout. It is named by its own id so the
    // C400's chuangmi id cannot stand in for it.
    assert(isC701("chuangmi.camera.079ae2"));
    assert(!isC701("chuangmi.camera.039a04"));
    assert(!isDualLens("chuangmi.camera.079ae2"));
    assert(sdRecordingChannel("chuangmi.camera.079ae2", "") == 0);
    assert(sdRecordingChannel("chuangmi.camera.079ae2", "1") == 0);
    assert(supportsSdPlayback("chuangmi.camera.079ae2"));
    assert(!supportsSdPlayback("chuangmi.camera.079ae1"));

    // The indoor C400 uses a different cloud model id from the older CW400,
    // but remains a motorized single-lens camera.
    assert(hasMotor("chuangmi.camera.039a04"));
    assert(!isDualLens("chuangmi.camera.039a04"));
    assert(sdRecordingChannel("chuangmi.camera.039a04", "1") == 0);
    assert(supportsSdPlayback("chuangmi.camera.039a04"));
    assert(supportsSdPlayback("isa.camera.hlc8a"));
    assert(!supportsSdPlayback("xiaomi.camera.unverified"));

    // The 2K Pro PTZ is single-lens, channel 0, and played the way Mi Home's
    // plugin plays it: over UDP (it offers nothing else), autoswitchtolive 0,
    // starting inside a clip, and leaving by a media stop and start. The
    // verified models keep the request they were verified with.
    assert(xv::isPtz2kPro("chuangmi.camera.021a04"));
    assert(!xv::isPtz2kPro("chuangmi.camera.021"));
    assert(!isDualLens("chuangmi.camera.021a04"));
    assert(sdRecordingChannel("chuangmi.camera.021a04", "") == 0);
    assert(supportsSdPlayback("chuangmi.camera.021a04"));
    assert(hasMotor("chuangmi.camera.021a04"));
    assert(xv::ptzRepeatMs("chuangmi.camera.021a04") == 200);
    assert(xv::ptzRepeatMs("isa.camera.hlc8a") == 300);
    {
        const xv::SdPlaybackQuirks pro = xv::sdPlaybackQuirks("chuangmi.camera.021a04");
        assert(pro.transport.empty());
        assert(!pro.autoSwitchToLive);
        assert(pro.seeksInClip);
        assert(pro.resumeLiveOnStop);
        assert(pro.eventKinds);
        assert(pro.fastSpeeds);

        const xv::SdPlaybackQuirks cw400 = xv::sdPlaybackQuirks("isa.camera.hlc8a");
        assert(cw400.transport == "tcp");
        assert(cw400.autoSwitchToLive);
        assert(!cw400.seeksInClip);
        assert(!cw400.resumeLiveOnStop);
        assert(!cw400.fastSpeeds);
    }

    // EC6 Dual Pro: the pan-tilt lens with its pad and the 2K Pro's playback
    // request shape over TCP on channel 0, and the fixed lens as a second tile
    // that records on channel 10 and cannot be turned.
    assert(xv::isEc6Dual("chuangmi.camera.068ac1"));
    assert(isDualLens("chuangmi.camera.068ac1"));
    assert(hasMotor("chuangmi.camera.068ac1"));
    assert(supportsSdPlayback("chuangmi.camera.068ac1"));
    assert(sdRecordingChannel("chuangmi.camera.068ac1", "") == 0);
    assert(sdRecordingChannel("chuangmi.camera.068ac1", "1") == 10);
    {
        xv::CameraConfig ec6;
        ec6.model = "chuangmi.camera.068ac1";
        assert(ec6.motorised());
        ec6.channel = "1";
        assert(!ec6.motorised());
    }
    {
        const xv::SdPlaybackQuirks ec6 = xv::sdPlaybackQuirks("chuangmi.camera.068ac1");
        assert(ec6.transport == "tcp");
        assert(!ec6.autoSwitchToLive && ec6.seeksInClip && ec6.fastSpeeds);
        assert(!ec6.resumeLiveOnStop && !ec6.eventKinds && ec6.cloudEvents);
    }

    assert(isC500("mxiang.camera.c500en"));
    assert(hasMotor("mxiang.camera.c500en"));
    assert(!hasMotor("xiaomi.camera.unverified"));

    assert(hasMotor("xiaomi.camera.c302o"));
    xv::CameraConfig c302;
    c302.model = "xiaomi.camera.c302o";
    assert(c302.motorised());

    // The CW500 records its two lenses as 0 and 10. Channel 1 is a slot the
    // firmware never allocates.
    assert(isDualLens("isa.camera.500dh"));
    assert(sdRecordingChannel("isa.camera.500dh", "") == 0);
    assert(sdRecordingChannel("isa.camera.500dh", "0") == 0);
    assert(sdRecordingChannel("isa.camera.500dh", "1") == 10);

    assert(isDualLens("isa.camera.cw501d"));
    assert(sdRecordingChannel("isa.camera.cw501d", "") == 0);
    assert(sdRecordingChannel("isa.camera.cw501d", "1") == 10);

    assert(isDualLens("mxiang.camera.c500os"));
    xv::CameraConfig c500Dual;
    c500Dual.model = "mxiang.camera.c500os";
    assert(c500Dual.motorised());
    c500Dual.channel = "1";
    assert(!c500Dual.motorised());

    // The other spellings of the same board have to agree, or one config would
    // browse an empty catalogue while another worked.
    assert(sdRecordingChannel("chuangmi.camera.cw500", "1") == 10);
    assert(sdRecordingChannel("isa.camera.hlmax", "1") == 10);

    // Only the motor belongs to one lens; both pictures reach the card.
    xv::CameraConfig second;
    second.model = "isa.camera.500dh";
    second.channel = "1";
    assert(!second.motorised());
    assert(sdRecordingChannel(second.model, second.channel) == 10);

    second.model = "isa.camera.cw501d";
    assert(!second.motorised());
    assert(sdRecordingChannel(second.model, second.channel) == 10);

    return 0;
}
