#ifndef FL_CROUCH_POSE_H
#define FL_CROUCH_POSE_H
// Apex Legends ptpov_vinson steady crouch hold + 14-frame sprintslide_0.cast (@ 30 FPS)
// converted to Source 1 camera space (+X forward, +Y left, +Z up).
// Pivoted around compiled L4D2 def_c_base (vanilla_root_camera from retarget_audit.json)
// with L4D2/Apex FOV-depth matched crouch hold offset verified against live Apex footage.
typedef struct { float pos[3]; float quat[4]; } AdsSlideKey;
enum { ADS_SLIDE_KEY_COUNT = 14 };
static const float crouch_pivot_pos[3] = {21.319789f, -3.495323f, -7.020959f};
static const float crouch_hold_dpos[3] = {+3.600000f, +0.900000f, -0.150000f};
static const float crouch_hold_quat[4] = {-0.498480f, -0.000261f, -0.004373f, +0.866890f};
static const AdsSlideKey sprintslide_keys[ADS_SLIDE_KEY_COUNT] = {
    {{-0.367199f, -1.261757f, -0.160160f}, {-0.148414f, -0.008383f, +0.062746f, +0.986897f}},
    {{-0.211049f, -1.265342f, -0.075796f}, {-0.152678f, -0.001320f, +0.024615f, +0.987968f}},
    {{+0.286915f, -1.220429f, -0.777211f}, {-0.168151f, -0.009094f, +0.020000f, +0.985516f}},
    {{+1.023054f, -1.126670f, -3.091472f}, {-0.194353f, -0.027275f, +0.031211f, +0.980055f}},
    {{+2.108272f, -1.003734f, -4.517666f}, {-0.232036f, -0.041640f, +0.039799f, +0.971000f}},
    {{+2.920094f, -0.743854f, -3.694217f}, {-0.318281f, +0.007496f, +0.046205f, +0.946840f}},
    {{+3.122972f, -0.310834f, -2.299303f}, {-0.408352f, +0.060169f, +0.041832f, +0.909878f}},
    {{+2.942401f, +0.171795f, -0.987488f}, {-0.458858f, +0.048105f, +0.031594f, +0.886644f}},
    {{+2.692067f, +0.590269f, -0.098311f}, {-0.495383f, +0.025207f, +0.018387f, +0.868114f}},
    {{+2.626965f, +0.814414f, +0.161520f}, {-0.504766f, +0.012918f, +0.007214f, +0.863129f}},
    {{+2.837434f, +0.877863f, +0.042488f}, {-0.498766f, +0.011274f, +0.000157f, +0.866664f}},
    {{+3.165303f, +0.900359f, -0.054526f}, {-0.497175f, +0.006758f, -0.003304f, +0.867618f}},
    {{+3.467282f, +0.904206f, -0.124173f}, {-0.497787f, +0.002004f, -0.004277f, +0.867286f}},
    {{+3.600000f, +0.900000f, -0.150000f}, {-0.498480f, -0.000261f, -0.004373f, +0.866890f}},
};
#endif
