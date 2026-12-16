// --probe-services: every override of ov_system.c, ov_input.c, ov_media.c, ov_nfp.c, swkbd.c and
// ov_gfx.c called the way guest code calls it: by its synthetic address through rt_call / rt_dispatch, with AAPCS64
// arguments, on the guest main thread. Checks that each one matches a relocation of the loaded modules, then the
// values: language, operation mode, notification messages, account, time round trips, controllers, codec state,
// graphics records, the system events behind nfp and vi, the software keyboard with arguments built by the guest SDK
// (answers from GALAXY_SWKBD_ANSWER, then the window pressed by GALAXY_SWKBD_TEST) and the shared fonts when
// tools/extract_fonts.py has written them. The named fatal stubs, and the account UID of a second run, are checked in
// child processes (this executable again, GALAXY_PROBE_SERVICES_CHILD=<case>).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cfg.h"
#include "fs.h"
#include "gfx.h"
#include "host.h"
#include "input.h"
#include "kernel.h"
#include "ov.h"
#include "platform/platform.h"
#include "utf16.h"
#include "ui_text.h"

#define CHILD_ENV "GALAXY_PROBE_SERVICES_CHILD"
#define TRY_WAIT_SYSTEM_EVENT "_ZN2nn2os18TryWaitSystemEventEPNS0_15SystemEventTypeE"

typedef struct { const char *key, *name; int fatal; uint64_t addr; int bound, calls; } Ov;
static Ov ovs[] = {
    // ov_system.c: nn::oe
    {"oe.Initialize", "_ZN2nn2oe10InitializeEv"},
    {"oe.GetDesiredLanguage", "_ZN2nn2oe18GetDesiredLanguageEv"},
    {"oe.SetPerformanceConfiguration", "_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi"},
    {"oe.SetCpuBoostMode", "_ZN2nn2oe15SetCpuBoostModeENS0_12CpuBoostModeE"},
    {"oe.GetOperationMode", "_ZN2nn2oe16GetOperationModeEv"},
    {"oe.SetFocusHandlingMode", "_ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE"},
    {"oe.GetCurrentFocusState", "_ZN2nn2oe20GetCurrentFocusStateEv"},
    {"oe.SetOperationModeChangedNotificationEnabled", "_ZN2nn2oe42SetOperationModeChangedNotificationEnabledEb"},
    {"oe.SetPerformanceModeChangedNotificationEnabled", "_ZN2nn2oe44SetPerformanceModeChangedNotificationEnabledEb"},
    // applet, am, oe (applet_host.c)
    {"applet.GetPreviousProgramIndex", "_ZN2nn6applet23GetPreviousProgramIndexEv"},
    {"applet.GetAppletResourceUserId", "_ZN2nn6applet23GetAppletResourceUserIdEv"},
    {"am.GetAppletResourceUserId", "_ZN2nn2am23GetAppletResourceUserIdEv"},
    {"oe.TryPopLaunchParameter", "_ZN2nn2oe21TryPopLaunchParameterEPmPvm"},
    {"oe.SetUserInactivityDetectionTimeExtended", "_ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb"},
    {"oe.FinishStartupLogo", "_ZN2nn2oe17FinishStartupLogoEv"},
    {"oe.TryPopNotificationMessage", "_ZN2nn2oe25TryPopNotificationMessageEPj"},
    {"prepo.SaveUid", "_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE"},
    {"nfp.Initialize", "_ZN2nn3nfp10InitializeEv"},
    {"nfp.Finalize", "_ZN2nn3nfp8FinalizeEv"},
    {"nfp.ListDevices", "_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii"},
    {"nfp.AttachAvailabilityChangeEvent", "_ZN2nn3nfp29AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE"},
    {"nfp.GetDeviceState", "_ZN2nn3nfp14GetDeviceStateERKNS0_12DeviceHandleE"},
    {"nfp.Mount", "_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE"},
    {"nfp.GetNpadId", "_ZN2nn3nfp9GetNpadIdEPjRKNS0_12DeviceHandleE"},
    {"nfp.AttachActivateEvent", "_ZN2nn3nfp19AttachActivateEventEPNS_2os15SystemEventTypeERKNS0_12DeviceHandleE"},
    {"nfp.AttachDeactivateEvent", "_ZN2nn3nfp21AttachDeactivateEventEPNS_2os15SystemEventTypeERKNS0_12DeviceHandleE"},
    {"nfp.StartDetection", "_ZN2nn3nfp14StartDetectionERKNS0_12DeviceHandleE"},
    {"nfp.StopDetection", "_ZN2nn3nfp13StopDetectionERKNS0_12DeviceHandleE"},
    {"nfp.GetTagInfo", "_ZN2nn3nfp10GetTagInfoEPNS0_7TagInfoERKNS0_12DeviceHandleE"},
    {"nfp.GetModelInfo", "_ZN2nn3nfp12GetModelInfoEPNS0_9ModelInfoERKNS0_12DeviceHandleE"},
    {"err.ShowError", "_ZN2nn3err9ShowErrorENS_6ResultE"},
    // SDK-internal (section 5.2)
    {"nndiagStartup", "nndiagStartup"},
    {"aoc.Initialize", "_ZN2nn3aoc10InitializeEv"},
    {"err.InitializeContextWriterApi", "_ZN2nn3err26InitializeContextWriterApiEv"},
    {"pctl.Initialize", "_ZN2nn4pctl10InitializeEv"},
    {"diag.InitializeApplicationAbortObserver", "_ZN2nn4diag34InitializeApplicationAbortObserverEv"},
    // account
    {"account.Initialize", "_ZN2nn7account10InitializeEv"},
    {"account.TryOpenPreselectedUser", "_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE"},
    {"account.CloseUser", "_ZN2nn7account9CloseUserERKNS0_10UserHandleE"},
    {"account.GetUserId", "_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE"},
    {"account.GetUserExistence", "_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE"},
    {"account.GetNickname", "_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE"},
    // time
    {"time.Initialize", "_ZN2nn4time10InitializeEv"},
    {"time.IsInitialized", "_ZN2nn4time13IsInitializedEv"},
    {"time.UserClock.GetCurrentTime", "_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"},
    {"time.NetworkClock.GetCurrentTime", "_ZN2nn4time26StandardNetworkSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"},
    {"time.ToCalendarTime",
     "_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeE"},
    {"time.ToCalendarTimeInUtc", "_ZN2nn4time19ToCalendarTimeInUtcERKNS0_9PosixTimeE"},
    {"time.ToPosixTimeFromUtc", "_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE"},
    {"time.ClockSnapshot.C1", "_ZN2nn4time13ClockSnapshotC1Ev"},
    {"time.CalculateSpanBetween", "_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_"},
    {"time.UserDifference",
     "_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_"},
    // pl
    // ov_input.c
    {"hid.InitializeNpad", "_ZN2nn3hid14InitializeNpadEv"},
    {"hid.SetSupportedNpadIdType", "_ZN2nn3hid22SetSupportedNpadIdTypeEPKjm"},
    {"hid.SetSupportedNpadStyleSet",
     "_ZN2nn3hid24SetSupportedNpadStyleSetENS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE"},
    {"hid.GetNpadStyleSet", "_ZN2nn3hid15GetNpadStyleSetERKj"},
    {"hid.GetNpadState.FullKey", "_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj"},
    {"hid.GetNpadState.Handheld", "_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj"},
    {"hid.GetNpadState.JoyDual", "_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj"},
    {"hid.GetNpadState.JoyLeft", "_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj"},
    {"hid.GetNpadState.JoyRight", "_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj"},
    {"hid.SetNpadJoyHoldType", "_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE"},
    {"hid.ShowControllerSupport",
     "_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20ControllerSupportArgE"},
    {"hid.InitializeMouse", "_ZN2nn3hid15InitializeMouseEv"},
    {"hid.GetVibrationDeviceHandles",
     "_ZN2nn3hid25GetVibrationDeviceHandlesEPNS0_21VibrationDeviceHandleEiRKjNS_4util10BitFlagSetILi32ENS0_"
     "12NpadStyleTagEEE"},
    {"hid.GetSixAxisSensorHandles",
     "_ZN2nn3hid23GetSixAxisSensorHandlesEPNS0_19SixAxisSensorHandleEiRKjNS_4util10BitFlagSetILi32ENS0_"
     "12NpadStyleTagEEE"},
    {"hid.InitializeVibrationDevice", "_ZN2nn3hid6detail25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE"},
    {"hid.SendVibrationValue",
     "_ZN2nn3hid6detail18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE"},
    {"hid.SendVibrationValues",
     "_ZN2nn3hid6detail19SendVibrationValuesEPKNS0_21VibrationDeviceHandleEPKNS0_14VibrationValueEi"},
    {"hid.GetActualVibrationValue",
     "_ZN2nn3hid6detail23GetActualVibrationValueEPNS0_14VibrationValueERKNS0_21VibrationDeviceHandleE"},
    {"hid.GetVibrationDeviceInfo",
     "_ZN2nn3hid6detail22GetVibrationDeviceInfoEPNS0_19VibrationDeviceInfoERKNS0_21VibrationDeviceHandleE"},
    {"hid.IsVibrationDeviceMounted", "_ZN2nn3hid6detail24IsVibrationDeviceMountedEPbRKNS0_21VibrationDeviceHandleE"},
    {"hid.IsVibrationPermitted", "_ZN2nn3hid6detail20IsVibrationPermittedEPb"},
    {"hid.PermitVibration", "_ZN2nn3hid6detail15PermitVibrationEb"},
    {"hid.StartSixAxisSensor", "_ZN2nn3hid6detail18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE"},
    {"hid.StopSixAxisSensor", "_ZN2nn3hid6detail17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE"},
    {"hid.GetSixAxisSensorStates",
     "_ZN2nn3hid6detail22GetSixAxisSensorStatesEPiPNS0_18SixAxisSensorStateEiRKNS0_19SixAxisSensorHandleE"},
    {"hid.GetSixAxisSensorState",
     "_ZN2nn3hid6detail21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE"},
    // ov_media.c
    {"codec.GetWorkBufferSize", "_ZN2nn5codec36GetHardwareOpusDecoderWorkBufferSizeEiii"},
    // ov_gfx.c
    {"nv.SetGraphicsAllocator", "_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_"},
    {"nv.InitializeGraphics", "_ZN2nv18InitializeGraphicsEPvm"},
    {"vi.Initialize", "_ZN2nn2vi10InitializeEv"},
    {"vi.OpenDefaultDisplay", "_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE"},
    {"vi.CreateLayer", "_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE"},
    {"vi.GetNativeWindow", "_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE"},
    {"vi.SetLayerCrop", "_ZN2nn2vi12SetLayerCropEPNS0_5LayerEiiii"},
    {"oe.EnterExitRequestHandlingSection", "_ZN2nn2oe31EnterExitRequestHandlingSectionEv"},
    {"oe.LeaveExitRequestHandlingSection", "_ZN2nn2oe31LeaveExitRequestHandlingSectionEv"},
    {"oe.EnableRecording", "_ZN2nn2oe15EnableRecordingEv"},
    {"oe.DisableRecording", "_ZN2nn2oe16DisableRecordingEv"},
    {"account.PushOpenUsers", "_ZN2nn7account13PushOpenUsersEv"},
    {"account.PopOpenUsers", "_ZN2nn7account12PopOpenUsersEPiPNS0_10UserHandleEi"},
    {"account.ListAllUsers", "_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi"},
    {"nfp.Unmount", "_ZN2nn3nfp7UnmountERKNS0_12DeviceHandleE"},
    {"hid.GetNpadJoyHoldType", "_ZN2nn3hid18GetNpadJoyHoldTypeEv"},
    {"hid.SetNpadJoyAssignmentModeSingle", "_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj"},
    {"hid.SetNpadJoyAssignmentModeDual", "_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj"},
    {"hid.BindNpadStyleSetUpdateEvent",
     "_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS3_14EventClearModeE"},
    {"hid.InitializeTouchScreen.ii", "_ZN2nn3hid21InitializeTouchScreenEii"},
    {"hid.GetTouchScreenStates16", "_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi"},
    {"hid.GetTouchScreenState1", "_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE"},
    {"hid.public.StartSixAxisSensor", "_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE"},
    {"hid.public.StopSixAxisSensor", "_ZN2nn3hid17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE"},
    {"hid.public.GetSixAxisSensorState",
     "_ZN2nn3hid21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE"},
    {"hid.IsSixAxisSensorAtRest", "_ZN2nn3hid21IsSixAxisSensorAtRestERKNS0_19SixAxisSensorHandleE"},
    {"hid.GetGyroscopeZeroDriftMode", "_ZN2nn3hid25GetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleE"},
    {"hid.SetGyroscopeZeroDriftMode",
     "_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE"},
    {"hid.public.SendVibrationValue",
     "_ZN2nn3hid18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE"},
    {"hid.public.InitializeVibrationDevice", "_ZN2nn3hid25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE"},
    {"hid.public.GetVibrationDeviceInfo",
     "_ZN2nn3hid22GetVibrationDeviceInfoEPNS0_19VibrationDeviceInfoERKNS0_21VibrationDeviceHandleE"},
    {"audio.InitializeAudioOutParameter", "_ZN2nn5audio27InitializeAudioOutParameterEPNS0_17AudioOutParameterE"},
    {"audio.OpenDefaultAudioOut",
     "_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventERKNS0_17AudioOutParameterE"},
    {"audio.StartAudioOut", "_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE"},
    {"audio.StopAudioOut", "_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE"},
    {"audio.CloseAudioOut", "_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE"},
    {"audio.AppendAudioOutBuffer", "_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE"},
    {"audio.GetReleasedAudioOutBuffer", "_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE"},
    {"audio.SetAudioOutBufferInfo", "_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm"},
    {"audio.GetAudioOutBufferDataPointer", "_ZN2nn5audio28GetAudioOutBufferDataPointerEPKNS0_14AudioOutBufferE"},
    {"audio.AcquireAudioDeviceNotificationForOutput",
     "_ZN2nn5audio39AcquireAudioDeviceNotificationForOutputEPNS_2os11SystemEventE"},
    {"audio.GetActiveAudioDeviceChannelCountForOutput", "_ZN2nn5audio41GetActiveAudioDeviceChannelCountForOutputEv"},
    {"audio.SetAudioDeviceOutputVolume", "_ZN2nn5audio26SetAudioDeviceOutputVolumeEPKNS0_15AudioDeviceNameEf"},
    {"vi.GetDisplayVsyncEvent", "_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE"},
};
#define NOV ((int)(sizeof ovs / sizeof *ovs))

static const char *const observers[] = {"_ZN2nn2os21AllocateAddressRegionEPmm", "_ZN2nn2os19AllocateMemoryPagesEmm",
                                        "nnosInitialize", "nninitInitializeSdkModule", "nninitStartup", "nnMain"};
#define NOBS ((int)(sizeof observers / sizeof *observers))


static int failures, checks;
#define CHECK(cond, ...) \
    do { checks++; if (!(cond)) { failures++; printf("  FAIL: " __VA_ARGS__); putchar('\n'); } } while (0)

static Cpu *gc;            // the guest thread the calls run on
static uint64_t probe_uid[2];

static Ov *ov(const char *key) {
    for (int i = 0; i < NOV; i++)
        if (!strcmp(ovs[i].key, key)) return &ovs[i];
    rt_fatal("probe-services: no case %s", key);
}

static uint64_t U(const void *p) { return (uint64_t)(uintptr_t)p; }

// The override called through its synthetic address with x0..x7 = a[0..7]; caller-saved registers hold garbage, the
// callee-saved ones a pattern that must survive. Returns x0.
static uint64_t call8(const char *key, const uint64_t a[8]) {
    Ov *o = ov(key);
    for (int r = 8; r < 19; r++) gc->x[r] = 0xdead0000u + r;
    for (int r = 19; r < 30; r++) gc->x[r] = 0x1900u + r;
    uint64_t sp = gc->sp;
    uint64_t v = rt_call(gc, o->addr, 8, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
    int kept = gc->sp == sp;
    for (int r = 19; r < 30; r++) kept &= gc->x[r] == 0x1900u + r;
    CHECK(kept, "%s lost a callee-saved register or sp", key);
    o->calls++;
    return v;
}
#define CALL(key, ...) call8(key, (const uint64_t[8]){__VA_ARGS__})

static void bind_addresses(void) {
    for (int i = 0; i < NOV; i++) {
        GuestFn fn = hostfn_override(ovs[i].name);
        if (!fn) rt_fatal("probe-services: no HOST_OVERRIDE for %s", ovs[i].name);
        ovs[i].addr = hostfn_register(ovs[i].name, fn);
    }
}

static void *guest_alloc(uint64_t n) { return mem_kernel_alloc(n, 16); }

// ---- the guest-thread part
static char *lang(void) {
    static char s[9];
    uint64_t v = CALL("oe.GetDesiredLanguage", 0);
    memcpy(s, &v, 8);
    s[8] = 0;
    return s;
}

static void set_env(const char *name, const char *value) { plat_setenv(name, value); }   // NULL removes it
// A live setting read through a cfg_version cache: the environment wins, and the cfg_set (empty = the default) moves
// the version so the cache reads it again.
static void set_live(const char *name, const char *value) {
    set_env(name, value);
    cfg_set(name, value ? value : "");
}

static void probe_oe(void) {
    char *keep_lang = cfg_get("GALAXY_LANG") ? strdup(cfg_get("GALAXY_LANG")) : NULL;
    char *keep_locale = cfg_get("GALAXY_LOCALE") ? strdup(cfg_get("GALAXY_LOCALE")) : NULL;
    static const struct { const char *lang, *locale, *want; } cases[] = {
        {NULL, "en-US", "en-US"}, {NULL, "be-BY", "en-US"}, {NULL, "xx", "en-US"},     {NULL, "ja-JP", "ja"},
        {NULL, "fr-CA", "fr-CA"}, {NULL, "es-MX", "es-419"}, {NULL, "es_ES", "es"},     {NULL, "zh-Hant-TW", "zh-Hant"},
        {NULL, "zh-CN", "zh-Hans"}, {NULL, "en-GB", "en-GB"}, {NULL, "ru", "en-GB"},    {"ja", "fr-FR", "ja"},
        {"en-US", NULL, "en-US"}, {"zh-CN", NULL, "zh-Hans"}, {"zh-TW", NULL, "zh-Hant"},
        {"zh-Hans", NULL, "zh-Hans"}, {"zh-Hant", NULL, "zh-Hant"}, {"xx-YY", "ja-JP", "ja"},
        {NULL, "th-TH", "en-US"}, {"th", NULL, "en-US"}, {"THth", NULL, "en-US"}, {"pl", NULL, "en-GB"},
        {"pt", NULL, "pt-BR"}, {NULL, "pt-PT", "pt-BR"}, {"ru", NULL, "en-GB"}};
    int bad = 0;
    printf("oe: configured language (GALAXY_LANG=%s) is %s\n", keep_lang ? keep_lang : "", lang());
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        set_env("GALAXY_LANG", cases[i].lang);
        set_env("GALAXY_LOCALE", cases[i].locale);
        const char *got = lang();
        const char *want = cases[i].want;
        if (strcmp(got, want)) {
            bad++;
            printf("  FAIL: language for GALAXY_LANG=%s GALAXY_LOCALE=%s is %s, not %s\n", cases[i].lang ? cases[i].lang : "",
                   cases[i].locale ? cases[i].locale : "", got, want);
        }
    }
    set_env("GALAXY_LANG", NULL);
    set_env("GALAXY_LOCALE", NULL);
    char sys[16];
    snprintf(sys, sizeof sys, "%s", lang());
    set_env("GALAXY_LOCALE", "en-US");
    char def[16];
    snprintf(def, sizeof def, "%s", lang());
    set_env("GALAXY_LANG", keep_lang);
    set_env("GALAXY_LOCALE", keep_locale);
    free(keep_lang);
    free(keep_locale);
    checks++;
    failures += bad > 0;
    printf("oe: language %s by default (en-US locale), %s for this user's locale; %d locale/GALAXY_LANG cases %s\n",
           def, sys, (int)(sizeof cases / sizeof *cases), bad ? "FAILED" : "ok");

    CALL("oe.Initialize", 0);
    CALL("oe.SetPerformanceConfiguration", 1, 0x92220008);
    CALL("oe.SetCpuBoostMode", 0);
    uint64_t mode = CALL("oe.GetOperationMode", 0);
    CHECK((uint32_t)mode == (uint32_t)!ov_handheld(), "operation mode %llu", (unsigned long long)mode);
    CALL("oe.SetFocusHandlingMode", 1);
    CHECK((uint32_t)CALL("oe.GetCurrentFocusState", 0) == 1, "focus state");
    CALL("oe.SetOperationModeChangedNotificationEnabled", 1);
    CALL("oe.SetPerformanceModeChangedNotificationEnabled", 1);
    CHECK((int32_t)CALL("applet.GetPreviousProgramIndex", 0) == -1, "previous program index");
    CHECK(CALL("applet.GetAppletResourceUserId", 0) == 1 && CALL("am.GetAppletResourceUserId", 0) == 1, "ARUID");
    uint64_t size = 99;
    uint8_t param[16];
    CHECK((uint8_t)CALL("oe.TryPopLaunchParameter", U(&size), U(param), sizeof param) == 0 && size == 0,
          "launch parameter");
    CALL("oe.SetUserInactivityDetectionTimeExtended", 1);
    CALL("oe.FinishStartupLogo", 0);
}

static void probe_messages(void) {
    uint32_t m = 0;
    CHECK((uint8_t)CALL("oe.TryPopNotificationMessage", U(&m)) == 0, "a message before any was pushed");
    oe_push_message(0x1f);
    oe_push_message(0x20);
    CHECK((uint8_t)CALL("oe.TryPopNotificationMessage", U(&m)) == 1 && m == 0x1f, "TryPop after a push: %#x", m);
    CHECK((uint8_t)CALL("oe.TryPopNotificationMessage", U(&m)) == 1 && m == 0x20, "the second TryPop: %#x", m);
    CHECK((uint8_t)CALL("oe.TryPopNotificationMessage", U(&m)) == 0, "a message after both were popped");
    printf("oe: notification messages pushed then popped in order by TryPop: %s\n", m == 0x20 ? "ok" : "FAILED");
}

// A system event bound by an override: not signalled, then signalled through the kernel, then (auto-clear) cleared.
static int event_works(uint64_t ev, int autoclear) {
    static uint64_t try_wait;
    if (!try_wait && !(try_wait = ldr_symbol(TRY_WAIT_SYSTEM_EVENT))) rt_fatal("probe-services: no %s", TRY_WAIT_SYSTEM_EVENT);
    int before = (uint8_t)rt_call(gc, try_wait, 1, ev);
    kern_signal_system_event(ev);
    int after = (uint8_t)rt_call(gc, try_wait, 1, ev);
    int again = (uint8_t)rt_call(gc, try_wait, 1, ev);
    return !before && after && again == !autoclear;
}

static void probe_applet(void) {
    uint8_t *report = guest_alloc(0x100);
    uint64_t uid[2] = {1, 2};
    CHECK(CALL("prepo.SaveUid", U(report), U(uid)) == 0, "PlayReport::Save(uid)");
    cfg_set("GALAXY_AMIIBO", "");   // an amiibo set in galaxy.ini would give the reader a device (ov_nfp.c reader_on)
    CHECK(CALL("nfp.Initialize", 0) == 0, "nfp initialize");
    uint8_t handles[64];
    int32_t count = 7;
    CHECK((uint32_t)CALL("nfp.ListDevices", U(handles), U(&count), 4) == 0x8073 && count == 0, "nfp ListDevices");
    uint64_t ev = U(guest_alloc(0x100));
    CHECK(CALL("nfp.AttachAvailabilityChangeEvent", ev) == 0, "AttachAvailabilityChangeEvent");
    int nfp_event = event_works(ev, 0);
    CHECK(nfp_event, "the nfp availability event does not work as a manual-clear system event");
    CHECK((uint32_t)CALL("nfp.GetDeviceState", U(handles)) == 0, "nfp device state");
    static const char *const none[] = {"nfp.Mount", "nfp.GetNpadId", "nfp.AttachActivateEvent", "nfp.AttachDeactivateEvent",
                                       "nfp.StartDetection", "nfp.StopDetection", "nfp.GetTagInfo", "nfp.GetModelInfo"};
    uint8_t out[0x100];
    for (size_t i = 0; i < sizeof none / sizeof *none; i++) {
        int first_is_handle = !strcmp(none[i], "nfp.Mount") || strstr(none[i], "Detection");
        uint64_t r = first_is_handle ? CALL(none[i], U(handles), 0, 0) : CALL(none[i], U(out), U(handles));
        CHECK((uint32_t)r == 0x8073, "%s: %#x, not device-not-found", none[i], (uint32_t)r);
    }
    CHECK(CALL("nfp.Finalize", 0) == 0, "nfp finalize");
    CALL("err.ShowError", 0x2a8);
    CALL("nndiagStartup", 0);
    CALL("aoc.Initialize", 0);
    CALL("err.InitializeContextWriterApi", 0);
    CALL("pctl.Initialize", 0);
    CALL("diag.InitializeApplicationAbortObserver", 0);
    printf("applet/prepo/nfp/err: launch parameter none, play reports local, no NFC device, "
           "availability event (bound through the SDK's CreateSystemEvent) %s\n", nfp_event ? "ok" : "FAILED");
}

static void probe_account(void) {
    uint64_t h[3] = {0}, uid[2] = {0}, other[2] = {5, 6}, direct[2];
    uint8_t exists = 0;
    char nick[33];
    CALL("account.Initialize", 0);
    CHECK((uint8_t)CALL("account.TryOpenPreselectedUser", U(h)) == 1, "TryOpenPreselectedUser");
    CHECK(CALL("account.GetUserId", U(uid), U(h)) == 0 && (uid[0] || uid[1]), "GetUserId");
    account_uid(direct);
    CHECK(uid[0] == direct[0] && uid[1] == direct[1], "GetUserId differs from account_uid");
    CHECK(CALL("account.GetUserExistence", U(&exists), U(uid)) == 0 && exists == 1, "GetUserExistence");
    CHECK(CALL("account.GetUserExistence", U(&exists), U(other)) == 0 && exists == 0, "GetUserExistence (other)");
    CHECK(CALL("account.GetNickname", U(nick), U(uid)) == 0 && !strcmp(nick, "Local"), "GetNickname");
    CALL("account.CloseUser", U(h));
    CHECK(CALL("account.GetUserId", U(uid), U(h)) != 0, "GetUserId on a closed handle");
    probe_uid[0] = direct[0];
    probe_uid[1] = direct[1];
}

typedef struct { int16_t year; int8_t month, day, hour, minute, second, pad; } Cal;
typedef struct { int32_t day_of_week, day_of_year; char name[8]; uint8_t dst, pad[3]; int32_t utc_offset; } CalInfo;

static int64_t posix_of(const Cal *c) { return (int64_t)CALL("time.ToPosixTimeFromUtc", U(c)); }
static Cal utc_of(int64_t t) {
    uint64_t v = CALL("time.ToCalendarTimeInUtc", U(&t));
    Cal c;
    memcpy(&c, &v, 8);
    return c;
}

static void probe_time(void) {
    CHECK(CALL("time.Initialize", 0) == 0 && (uint8_t)CALL("time.IsInitialized", 0) == 1, "time initialize");
    int64_t user = 0, net = 0, now = (int64_t)time(NULL);
    CHECK(CALL("time.UserClock.GetCurrentTime", U(&user)) == 0 && CALL("time.NetworkClock.GetCurrentTime", U(&net)) == 0 &&
          llabs(user - now) <= 2 && llabs(net - now) <= 2, "system clocks %lld/%lld vs %lld", (long long)user,
          (long long)net, (long long)now);

    static const int64_t ts[] = {0, 86399, 951782400, 1700000000, 4102444800ll, -31536000, -62135596800ll, 253402300799ll};
    int rt_bad = 0;
    for (size_t i = 0; i < sizeof ts / sizeof *ts; i++) {
        Cal c = utc_of(ts[i]);
        if (posix_of(&c) != ts[i]) rt_bad++;
    }
    Cal leap = utc_of(951782400);   // 2000-02-29 00:00:00 UTC
    CHECK(leap.year == 2000 && leap.month == 2 && leap.day == 29 && !leap.hour && !leap.minute && !leap.second,
          "951782400 is %d-%d-%d", leap.year, leap.month, leap.day);
    Cal carry = {2023, 13, 1, 0, 0, 0, 0};   // month 13 carries into the next year
    CHECK(posix_of(&carry) == 1704067200, "ToPosixTimeFromUtc does not carry month 13");
    CHECK(!rt_bad, "%d of %d UTC round trips failed", rt_bad, (int)(sizeof ts / sizeof *ts));

    Cal local = {0};
    CalInfo info = {0};
    int64_t t = 1700000000;
    CHECK(CALL("time.ToCalendarTime", U(&local), U(&info), U(&t)) == 0, "ToCalendarTime");
    int64_t back = posix_of(&local);
    int64_t day = (t + info.utc_offset) / 86400;
    CHECK(back - t == info.utc_offset && info.day_of_week == (int32_t)((day + 4) % 7),
          "local calendar time does not round trip (offset %d, day of week %d)", info.utc_offset, info.day_of_week);
    int64_t neg = -1;
    CHECK(CALL("time.ToCalendarTime", U(&local), U(&info), U(&neg)) != 0, "ToCalendarTime of an invalid time succeeded");

    uint8_t *a = guest_alloc(0xd0), *b = guest_alloc(0xd0);
    memset(a, 0xaa, 0xd0);
    CALL("time.ClockSnapshot.C1", U(a));
    int zero = 1;
    for (int i = 0; i < 0xd0; i++) zero &= !a[i];
    CHECK(zero, "ClockSnapshot() did not clear the snapshot");
    CALL("time.ClockSnapshot.C1", U(b));   // two cleared snapshots: the same (zero) steady clock source
    int64_t span = -1;
    CHECK(CALL("time.CalculateSpanBetween", U(&span), U(a), U(b)) == 0 && span >= 0, "span between snapshots");
    CHECK(CALL("time.UserDifference", U(a), U(b)) == 0, "user clock difference");
    b[0x98] ^= 1;   // the steady clock's source id (ClockSnapshot +0x90: value, +0x98: source)
    CHECK((uint32_t)CALL("time.CalculateSpanBetween", U(&span), U(a), U(b)) == 0x18074u, "span across sources");
    printf("time: ToCalendarTimeInUtc/ToPosixTimeFromUtc round trip %d values %s; local %04d-%02d-%02d %02d:%02d zone %s "
           "offset %+d s; snapshot location %s\n", (int)(sizeof ts / sizeof *ts), rt_bad ? "FAILED" : "ok", local.year,
           local.month, local.day, local.hour, local.minute, info.name, info.utc_offset, (const char *)(a + 0xa8));
}

#define STD_GRAVITY 9.80665f   // SDL_STANDARD_GRAVITY

static int near3(const float *v, double x, double y, double z, double tol) {
    return fabs(v[0] - x) <= tol && fabs(v[1] - y) <= tol && fabs(v[2] - z) <= tol;
}
// A gyro sample: rate plus noise. Uniform noise of half-width amp from a fixed LCG, so every run reads the same.
static void noisy(const double rate[3], double amp, uint32_t *seed, double out[3]) {
    for (int i = 0; i < 3; i++) {
        *seed = *seed * 1664525u + 1013904223u;
        out[i] = rate[i] + amp * ((double)(*seed >> 8) / (1 << 24) * 2 - 1);
    }
}

// Feed secs of samples at the sensor thread's 4 ms; returns the yaw (angle z, revolutions) the last state reads.
static double feed_for(MotionFusion *m, const double acc[3], const double rate[3], double amp, uint32_t *seed,
                       double secs, uint64_t *t) {
    MotionState s;
    double g[3];
    for (int i = 0; i < (int)(secs * 250 + 0.5); i++) {
        noisy(rate, amp, seed, g);
        motion_feed(m, acc, g, *t += 4000000);
    }
    return motion_read(m, &s, 1, *t + 1000000) == 1 ? s.angle[2] : NAN;
}

static int at_rest(const MotionState *s) {
    return !s->attributes && !s->sampling && near3(s->acc, 0, 0, -1, 0) && near3(s->gyro, 0, 0, 0, 0) &&
           near3(s->dir, 1, 0, 0, 0) && near3(s->dir + 3, 0, 1, 0, 0) && near3(s->dir + 6, 0, 0, 1, 0);
}

// Vibration and six-axis handles, values and states with no gamepad motion (the sensor is stopped before the reads that
// check the rest state), the SDL -> Switch axis mapping and the sensor fusion on a private instance.
static void probe_feedback(uint32_t pid, uint32_t style) {
    uint32_t six = ov_handheld() ? 4 : 3, vh[2] = {0}, sh[2] = {0}, dual[2] = {0}, zero = 0;
    CHECK((int32_t)CALL("hid.GetVibrationDeviceHandles", U(vh), 2, U(&pid), style) == 2 && vh[0] == (six | pid << 8) &&
          vh[1] == (0x10000 | six | pid << 8), "vibration handles %#x %#x", vh[0], vh[1]);
    CHECK((int32_t)CALL("hid.GetSixAxisSensorHandles", U(sh), 2, U(&pid), style) == 1 && sh[0] == (0x20000 | six | pid << 8),
          "six-axis handle %#x", sh[0]);
    CHECK((int32_t)CALL("hid.GetVibrationDeviceHandles", U(dual), 2, U(&zero), 4) == 2 && dual[0] == 5 &&
          dual[1] == 0x10005, "Joy-Con pair vibration handles %#x %#x (SDK: 0x5 0x10005)", dual[0], dual[1]);
    char *keep_r = cfg_get("GALAXY_RUMBLE") ? strdup(cfg_get("GALAXY_RUMBLE")) : NULL;
    char *keep_m = cfg_get("GALAXY_MOTION") ? strdup(cfg_get("GALAXY_MOTION")) : NULL;
    set_env("GALAXY_RUMBLE", "0");
    set_env("GALAXY_MOTION", "0");
    uint32_t none[2] = {0xdead, 0xdead}, six_off[2] = {0};
    CHECK((int32_t)CALL("hid.GetVibrationDeviceHandles", U(none), 2, U(&pid), style) == 0 && none[0] == 0xdead,
          "GALAXY_RUMBLE=0 still reports vibration handles");
    // GALAXY_MOTION is live: the handle stays (the sensor reads at rest while it is 0)
    CHECK((int32_t)CALL("hid.GetSixAxisSensorHandles", U(six_off), 2, U(&pid), style) == 1 && six_off[0] == sh[0],
          "GALAXY_MOTION=0 drops the six-axis handle %#x", six_off[0]);
    set_env("GALAXY_RUMBLE", keep_r);
    set_env("GALAXY_MOTION", keep_m);
    free(keep_r);
    free(keep_m);

    // Values with no amplitude: a connected gamepad stays still
    float v[2][4] = {{0, 100, 0, 400}, {0, 150, 0, 300}}, got[4] = {0};
    uint32_t info[2] = {9, 9};
    uint8_t flag = 0;
    CHECK(CALL("hid.InitializeVibrationDevice", U(&vh[0])) == 0 && CALL("hid.InitializeVibrationDevice", U(&vh[1])) == 0,
          "InitializeVibrationDevice");
    CHECK(CALL("hid.SendVibrationValue", U(&vh[0]), U(v[0])) == 0 && CALL("hid.GetActualVibrationValue", U(got), U(&vh[0])) == 0 &&
          !memcmp(got, v[0], sizeof got), "the actual value is not the one sent");
    CHECK(CALL("hid.SendVibrationValues", U(vh), U(v), 2) == 0 && CALL("hid.GetActualVibrationValue", U(got), U(&vh[1])) == 0 &&
          !memcmp(got, v[1], sizeof got), "a batch does not reach the right device");
    CHECK(CALL("hid.GetVibrationDeviceInfo", U(info), U(&vh[1])) == 0 && info[0] == 1 && info[1] == 2,
          "right device info %u/%u", info[0], info[1]);
    CHECK(CALL("hid.IsVibrationDeviceMounted", U(&flag), U(&vh[0])) == 0 && flag == 1 &&
          CALL("hid.IsVibrationDeviceMounted", U(&flag), U(&dual[0])) == 0 && flag == 0, "mounted devices");
    CHECK(CALL("hid.PermitVibration", 1) == 0 && CALL("hid.IsVibrationPermitted", U(&flag)) == 0 && flag == 1,
          "vibration permitted");

    MotionState *st = guest_alloc(17 * sizeof *st);
    memset(st, 0xa5, 17 * sizeof *st);
    int32_t count = -1;
    CALL("hid.StartSixAxisSensor", U(&sh[0]));
    CALL("hid.StopSixAxisSensor", U(&sh[0]));
    CHECK(CALL("hid.GetSixAxisSensorStates", U(&count), U(st), 16, U(&sh[0])) == 0 && count == 16, "six-axis count %d",
          count);
    int rest = 1, guard = 1;
    for (int i = 0; i < 16; i++) rest &= at_rest(&st[i]);
    for (size_t i = 0; i < sizeof *st; i++) guard &= ((uint8_t *)&st[16])[i] == 0xa5;
    CHECK(rest && guard, "stopped sensor: 16 states at rest %d, guard kept %d", rest, guard);
    memset(st, 0xa5, sizeof *st);
    CHECK(CALL("hid.GetSixAxisSensorState", U(st), U(&dual[0])) == 0 && at_rest(st), "a foreign handle reads at rest");

    // SDL axes: lying flat (push +y) is Switch gravity -z, standing on the bottom edge is -y; yaw about SDL +y is +z.
    double acc[3], gyro[3];
    input_motion_axes((const float[3]){0, STD_GRAVITY, 0}, (const float[3]){0, 1, 0}, acc, gyro);
    int flat = fabs(acc[0]) < 1e-6 && fabs(acc[1]) < 1e-6 && fabs(acc[2] + 1) < 1e-6 && gyro[2] == 1 && !gyro[0] && !gyro[1];
    input_motion_axes((const float[3]){0, 0, -STD_GRAVITY}, (const float[3]){0, 0, 1}, acc, gyro);
    int upright = fabs(acc[1] + 1) < 1e-6 && gyro[1] == -1;
    CHECK(flat && upright, "SDL -> Switch axes (flat %d, upright %d)", flat, upright);

    // Fusion: flat, then 90 degrees a second about z for 1 s: a quarter turn, x axis now along y
    MotionFusion *m = motion_new();
    uint64_t t = 1000000000ull;
    const double down[3] = {0, 0, -1}, still[3] = {0, 0, 0}, turn[3] = {0, 0, M_PI / 2};
    motion_feed(m, down, still, t);
    for (int i = 0; i < 250; i++) motion_feed(m, down, turn, t += 4000000);
    MotionState ms[16];
    int n = motion_read(m, ms, 16, t + 1000000);
    CHECK(n == 16 && ms[0].sampling == 251 && ms[15].sampling == 236 && ms[0].attributes == 1 &&
          fabs(ms[0].angle[2] - 0.25) < 0.002 && fabs(ms[0].gyro[2] - 0.25) < 1e-6 && near3(ms[0].dir, 0, 1, 0, 0.01) &&
          near3(ms[0].dir + 3, -1, 0, 0, 0.01) && near3(ms[0].dir + 6, 0, 0, 1, 0.01),
          "fusion quarter turn: %d states, sampling %lld, angle %.4f rev, x axis (%.3f %.3f %.3f)", n,
          (long long)ms[0].sampling, (double)ms[0].angle[2], (double)ms[0].dir[0], (double)ms[0].dir[1], (double)ms[0].dir[2]);
    double quarter = ms[0].angle[2];
    CHECK(motion_read(m, ms, 16, t + 300000000ull) == 0, "fusion states 300 ms after the last sample");
    // StartSixAxisSensor again in the middle of the turn (the bow drawn again): the states from before it are gone, and
    // the first one after it starts a fresh angle in a fresh frame; sampling numbers go on.
    for (int i = 0; i < 250; i++) motion_feed(m, down, turn, t += 4000000);
    motion_restart(m);
    int same = motion_read(m, ms, 16, t + 1000000);
    motion_feed(m, down, turn, t += 4000000);
    int next = motion_read(m, ms, 16, t + 1000000);
    CHECK(same == 0 && next == 1 && ms[0].sampling == 502 && fabs(ms[0].angle[2]) < 0.002 &&
          near3(ms[0].dir, 1, 0, 0, 0.01),
          "fusion restart: %d states in the frame of the Start, %d after one sample (sampling %lld, angle %.4f rev)", same,
          next, (long long)ms[0].sampling, (double)ms[0].angle[2]);
    // Gyro bias calibration on the private instance (not written to galaxy.ini): a large steady bias with resting noise
    // is measured and then subtracted, so a resting controller reads no rotation and its yaw holds; samples that swing
    // (the controller moved) are rejected and leave the measured bias in effect; an attempt without samples times out.
    const double bias[3] = {-0.031, -0.011, -0.141};
    double g[3];
    motion_calibrate_start(m, "probe pad", t);
    for (int i = 0; i < 375; i++) {
        for (int j = 0; j < 3; j++) g[j] = bias[j] + (i & 1 ? 0.01 : -0.01);
        motion_feed(m, down, g, t += 4000000);
    }
    int done = motion_calib_poll(m, t);
    for (int i = 0; i < 250; i++) motion_feed(m, down, bias, t += 4000000);
    motion_read(m, ms, 1, t + 1000000);
    CHECK(done == MOTION_CALIB_DONE && near3(ms[0].gyro, 0, 0, 0, 1e-4) && fabs(ms[0].angle[2]) < 1e-3 &&
          near3(ms[0].dir, 1, 0, 0, 0.001),
          "calibration: state %d, resting gyro %.5f %.5f %.5f rev/s, yaw %.5f rev after 1 s", done,
          (double)ms[0].gyro[0], (double)ms[0].gyro[1], (double)ms[0].gyro[2], (double)ms[0].angle[2]);
    motion_calibrate_start(m, "probe pad", t);
    for (int i = 0; i < 375; i++) {
        for (int j = 0; j < 3; j++) g[j] = bias[j] + (j == 0 && (i & 1) ? 0.2 : 0);
        motion_feed(m, down, g, t += 4000000);
    }
    int moved = motion_calib_poll(m, t);
    motion_feed(m, down, bias, t += 4000000);
    motion_read(m, ms, 1, t + 1000000);
    CHECK(moved == MOTION_CALIB_MOVED && near3(ms[0].gyro, 0, 0, 0, 1e-4),
          "calibration of a moving controller: state %d, resting gyro %.5f %.5f %.5f rev/s", moved,
          (double)ms[0].gyro[0], (double)ms[0].gyro[1], (double)ms[0].gyro[2]);
    motion_bias_reset(m);
    motion_calibrate_start(m, "probe pad", t);
    int waiting = motion_calib_poll(m, t + 1000000000ull), failed = motion_calib_poll(m, t + 6000000000ull);
    motion_feed(m, down, bias, t += 4000000);
    motion_read(m, ms, 1, t + 1000000);
    CHECK(waiting == MOTION_CALIB_COLLECTING && failed == MOTION_CALIB_FAILED &&
          fabs(ms[0].gyro[2] - bias[2] / (2 * M_PI)) < 1e-6,
          "calibration without samples: state %d after 1 s, %d after 6 s; after a reset the raw gyro passes", waiting,
          failed);
    // A sensor just switched on reads zero: the frame starts at the first reading, here standing on the bottom edge
    // (controller y up). Then the down is wrong by a quarter turn (laid flat without turning): a second held still
    // levels it to within 8 degrees.
    MotionFusion *u = motion_new();
    const double standing[3] = {0, -1, 0};
    motion_feed(u, still, still, t);
    int before = motion_read(u, ms, 16, t + 1000000);
    motion_feed(u, standing, still, t += 4000000);
    int first = motion_read(u, ms, 16, t + 1000000);
    int upright_y = first == 1 && near3(ms[0].dir + 3, 0, 0, 1, 0.01);
    for (int i = 0; i < 250; i++) motion_feed(u, down, still, t += 4000000);
    motion_read(u, ms, 16, t + 1000000);
    CHECK(before == 0 && upright_y && ms[0].dir[8] > 0.99,
          "fusion start and levelling: %d states before a reading, %d after (y up %d), z up %.3f after 1 s still",
          before, first, upright_y, (double)ms[0].dir[8]);

    // Drift at rest (gyro_auto_bias). Table noise is +-0.006 rad/s, a hand's +-0.03; drift is the yaw rate a
    // controller lying still reads, in rad/s, over the 10 s after the tracker had 10 s to learn.
    char *keep_auto = cfg_get("GALAXY_GYRO_AUTO_BIAS") ? strdup(cfg_get("GALAXY_GYRO_AUTO_BIAS")) : NULL;
    char *keep_cal = cfg_get("GALAXY_GYRO_CALIBRATION") ? strdup(cfg_get("GALAXY_GYRO_CALIBRATION")) : NULL;
    set_live("GALAXY_GYRO_CALIBRATION", "1");
    const double drift_b[3] = {0.02, -0.03, 0.05}, rev = 2 * M_PI;
    uint32_t seed = 1;
    double drift_rate[2];
    for (int on = 0; on < 2; on++) {
        set_live("GALAXY_GYRO_AUTO_BIAS", on ? "1" : "0");
        MotionFusion *d = motion_new();
        uint64_t td = t;
        feed_for(d, down, drift_b, 0.006, &seed, 10, &td);
        double y0 = feed_for(d, down, drift_b, 0.006, &seed, 0.004, &td);
        drift_rate[on] = (feed_for(d, down, drift_b, 0.006, &seed, 10, &td) - y0) * rev / 10;
    }
    CHECK(fabs(drift_rate[0] - drift_b[2]) < 0.002 && fabs(drift_rate[1]) < 0.001,
          "drift at rest: yaw %.5f rad/s with gyro_auto_bias off, %.5f on (bias %.3f)", drift_rate[0], drift_rate[1],
          drift_b[2]);
    // TotK Recomp's #1267 case: calibrated, then the bias moved by 0.01 rad/s (the controller warmed up). The tracker takes the
    // remainder on top of the calibrated bias, and a new calibration starts it over.
    MotionFusion *c = motion_new();
    uint64_t tc = t;
    motion_calibrate_start(c, "probe pad", tc);
    feed_for(c, down, drift_b, 0.006, &seed, 1.6, &tc);
    int cal = motion_calib_poll(c, tc);
    const double warm[3] = {drift_b[0], drift_b[1], drift_b[2] - 0.01};
    double c0 = feed_for(c, down, warm, 0.006, &seed, 0.004, &tc);
    double c_early = (feed_for(c, down, warm, 0.006, &seed, 0.5, &tc) - c0) * rev / 0.5;
    feed_for(c, down, warm, 0.006, &seed, 10, &tc);
    c0 = feed_for(c, down, warm, 0.006, &seed, 0.004, &tc);
    double c_late = (feed_for(c, down, warm, 0.006, &seed, 10, &tc) - c0) * rev / 10;
    CHECK(cal == MOTION_CALIB_DONE && fabs(c_early + 0.01) < 0.002 && fabs(c_late) < 0.001,
          "drift after calibration: state %d, yaw %.5f rad/s right after, %.5f once learned", cal, c_early, c_late);
    // In the hand: a slow aim, 0.05 rad/s (3 deg/s) of yaw with a hand's noise, for 10 s. Nothing is learned from it,
    // so the full turn reaches the game.
    MotionFusion *h = motion_new();
    uint64_t th = t;
    const double pan[3] = {0, 0, 0.05};
    double h0 = feed_for(h, down, pan, 0.03, &seed, 0.004, &th);
    double turned = (feed_for(h, down, pan, 0.03, &seed, 10, &th) - h0) * rev;
    CHECK(fabs(turned - 0.5) < 0.01, "slow aim in the hand: %.4f rad of the 0.5 turned", turned);
    // Levelling and drift together: the frame starts standing on the bottom edge, then the controller lies flat with
    // a bias on every axis. The bias tilts the fused down by bias / gain (0.05 / 4 rad, 0.7 degrees) until it is
    // learned; then the down is level, and yaw holds.
    MotionFusion *l = motion_new();
    uint64_t tl = t;
    feed_for(l, standing, drift_b, 0.006, &seed, 0.004, &tl);
    feed_for(l, down, drift_b, 0.006, &seed, 1, &tl);
    motion_read(l, ms, 1, tl + 1000000);
    double up_1s = ms[0].dir[8];
    feed_for(l, down, drift_b, 0.006, &seed, 10, &tl);
    double l0 = feed_for(l, down, drift_b, 0.006, &seed, 0.004, &tl);
    double l_rate = (feed_for(l, down, drift_b, 0.006, &seed, 10, &tl) - l0) * rev / 10;
    motion_read(l, ms, 1, tl + 1000000);
    CHECK(up_1s > 0.99 && ms[0].dir[8] > 0.99999 && fabs(l_rate) < 0.001,
          "levelling with drift: z up %.5f after 1 s, %.6f after 21 s, yaw %.5f rad/s", up_1s, (double)ms[0].dir[8],
          l_rate);
    printf("hid drift at rest: yaw %.5f rad/s off, %.5f on; after calibration %.5f, then %.5f; slow aim %.4f of 0.5 "
           "rad; levelled z %.5f, yaw %.5f rad/s\n",
           drift_rate[0], drift_rate[1], c_early, c_late, turned, up_1s, l_rate);
    set_live("GALAXY_GYRO_AUTO_BIAS", keep_auto);
    set_live("GALAXY_GYRO_CALIBRATION", keep_cal);
    free(keep_auto);
    free(keep_cal);
    printf("hid feedback: vibration handles %#x %#x, six-axis %#x, at rest when stopped; fusion quarter turn %.4f rev\n",
           vh[0], vh[1], sh[0], quarter);
}

static void probe_galaxy_services(uint32_t pid, uint32_t style);

static void probe_input(void) {
    uint32_t pid = ov_handheld() ? 0x20 : 0, other = ov_handheld() ? 0 : 0x20, ids[2] = {0, 0x20};
    uint32_t style = ov_handheld() ? 2 : 1;
    CALL("hid.InitializeNpad", 0);
    CALL("hid.SetSupportedNpadIdType", U(ids), 2);
    CALL("hid.SetSupportedNpadStyleSet", 3);
    CHECK((uint32_t)CALL("hid.GetNpadStyleSet", U(&pid)) == style && (uint32_t)CALL("hid.GetNpadStyleSet", U(&other)) == 0,
          "style sets");
    uint8_t st[5][40];
    memset(st, 0x55, sizeof st);
    static const char *const kinds[] = {"hid.GetNpadState.FullKey", "hid.GetNpadState.Handheld",
                                        "hid.GetNpadState.JoyDual", "hid.GetNpadState.JoyLeft",
                                        "hid.GetNpadState.JoyRight"};
    int connected = 0, no_buttons = 1;
    for (int i = 0; i < 5; i++) {
        CALL(kinds[i], U(st[i]), U(&pid));
        uint32_t attr;
        uint64_t buttons;
        memcpy(&attr, st[i] + 32, 4);
        memcpy(&buttons, st[i] + 8, 8);
        connected += attr & 1;
        no_buttons &= !buttons;
        if (attr & 1) CHECK(i == (ov_handheld() ? 1 : 0), "%s reports a connected controller", kinds[i]);
    }
    CHECK(connected == 1 && no_buttons, "controller states: %d connected", connected);
    CALL("hid.SetNpadJoyHoldType", 1);
    uint8_t res[8] = {0}, arg[0x80] = {0};
    CHECK(CALL("hid.ShowControllerSupport", U(res), U(arg)) == 0 && res[0] == 1, "controller support applet");
    CALL("hid.InitializeMouse", 0);
    probe_feedback(pid, style);
    probe_galaxy_services(pid, style);
    printf("hid: one connected %s controller (id %#x), no buttons\n",
           ov_handheld() ? "handheld" : "full-key", pid);
}

static void probe_media_gfx(void) {
    uint64_t ws = CALL("codec.GetWorkBufferSize", 48000, 2, 0);
    CHECK(ws > 0 && CALL("codec.GetWorkBufferSize", 44100, 2, 0) == 0, "Opus work buffer size");

    CALL("nv.SetGraphicsAllocator", 0x7000001000, 0x7000002000, 0x7000003000, 0x1234);
    uint8_t *mem = guest_alloc(0x1000);
    CALL("nv.InitializeGraphics", U(mem), 0x1000);
    const OvNvState *s = ov_nv_state();
    CHECK(s->graphics.alloc == 0x7000001000 && s->graphics.realloc == 0x7000003000 && s->graphics.user == 0x1234 &&
          s->memory == U(mem) &&
          s->memory_size == 0x1000 && s->initialized, "nv state not recorded");
    void *display = NULL, *layer = NULL, *window = NULL;
    CHECK(CALL("vi.OpenDefaultDisplay", U(&display)) != 0, "OpenDefaultDisplay before vi::Initialize");
    CALL("vi.Initialize", 0);
    CHECK(CALL("vi.OpenDefaultDisplay", U(&display)) == 0 && display, "OpenDefaultDisplay");
    CHECK(CALL("vi.CreateLayer", U(&layer), U(display)) == 0 && layer, "CreateLayer");
    CHECK(CALL("vi.CreateLayer", U(&layer), U(&layer)) != 0, "CreateLayer on an unknown display");
    CHECK(CALL("vi.GetNativeWindow", U(&window), U(layer)) == 0 && window, "GetNativeWindow");
    CHECK(CALL("vi.SetLayerCrop", U(layer), 0, 0, 1200, 960) == 0 && CALL("vi.SetLayerCrop", U(layer), 0, 0, 1920, 1080) == 0,
          "SetLayerCrop");
    uint64_t ev = U(guest_alloc(0x100));
    CHECK(CALL("vi.GetDisplayVsyncEvent", ev, U(display)) == 0, "GetDisplayVsyncEvent");
    int vsync = event_works(ev, 1);
    CHECK(vsync, "the vsync event does not work as an auto-clear system event");
    printf("codec/nv/vi: Opus work buffer size, allocators and work memory recorded, display %p layer %p window %p, layer crop, "
           "vsync event %s\n", display, layer, window, vsync ? "bound (auto-clear)" : "FAILED");
}


// ---- what Super Mario Galaxy 2 calls that DKB's games did not: the public hid names, touch, AudioOut, account, oe
static void probe_galaxy_services(uint32_t pid, uint32_t style) {
    CALL("oe.EnterExitRequestHandlingSection", 0);
    CALL("oe.LeaveExitRequestHandlingSection", 0);
    CALL("oe.EnableRecording", 0);
    CALL("oe.DisableRecording", 0);
    int32_t n = -1;
    uint64_t users[4][2] = {{0}};
    CHECK(CALL("account.ListAllUsers", U(&n), U(users), 4) == 0 && n == 1, "ListAllUsers: %d users", n);
    CHECK(CALL("account.PushOpenUsers", 0) == 0, "PushOpenUsers");
    n = -1;
    CHECK(CALL("account.PopOpenUsers", U(&n), U(users), 4) == 0 && (n == 0 || n == 1), "PopOpenUsers: %d", n);
    uint8_t handle[8] = {0};
    CHECK((uint32_t)CALL("nfp.Unmount", U(handle)) == 0x8073, "nfp Unmount without a device");

    CALL("hid.SetNpadJoyHoldType", 1);
    CHECK(CALL("hid.GetNpadJoyHoldType", 0) == 1, "GetNpadJoyHoldType after setting 1");
    CHECK(CALL("hid.SetNpadJoyAssignmentModeSingle", U(&pid)) == 0 && CALL("hid.SetNpadJoyAssignmentModeDual", U(&pid)) == 0,
          "Joy-Con assignment modes");
    uint64_t ev = U(guest_alloc(0x100));
    static uint64_t try_wait;
    if (!try_wait && !(try_wait = ldr_symbol(TRY_WAIT_SYSTEM_EVENT))) rt_fatal("probe-services: no %s", TRY_WAIT_SYSTEM_EVENT);
    CALL("hid.BindNpadStyleSetUpdateEvent", U(&pid), ev, 1);
    CHECK((uint8_t)rt_call(gc, try_wait, 1, ev) == 1, "the style-set event is signalled at the bind");
    CALL("hid.InitializeTouchScreen.ii", 0, 0);
    uint8_t touch[0x10 + 16 * 0x28], one[0x38];
    memset(touch, 0x55, sizeof touch), memset(one, 0x55, sizeof one);
    CHECK((int32_t)CALL("hid.GetTouchScreenStates16", U(touch), 1) == 1, "GetTouchScreenStates<16> gives one state");
    int32_t touches = -1;
    memcpy(&touches, touch + 8, 4);
    CALL("hid.GetTouchScreenState1", U(one));
    int32_t touches1 = -1;
    memcpy(&touches1, one + 8, 4);
    CHECK(touches == 0 && touches1 == 0, "touch states report %d and %d touches", touches, touches1);

    uint32_t six = ov_handheld() ? 4 : 3, sh = 0, vh[2] = {0};
    CHECK((int32_t)CALL("hid.GetSixAxisSensorHandles", U(&sh), 1, U(&pid), style) == 1 && sh == (0x20000 | six | pid << 8),
          "six-axis handle %#x", sh);
    uint8_t state[0x60];
    CHECK(CALL("hid.public.StartSixAxisSensor", U(&sh)) == 0, "StartSixAxisSensor");
    CHECK(CALL("hid.public.GetSixAxisSensorState", U(state), U(&sh)) == 0, "GetSixAxisSensorState");
    CHECK((uint8_t)CALL("hid.IsSixAxisSensorAtRest", U(&sh)) == 1, "IsSixAxisSensorAtRest");
    uint32_t drift = 0;
    CALL("hid.SetGyroscopeZeroDriftMode", U(&sh), U(&drift));
    CHECK((uint32_t)CALL("hid.GetGyroscopeZeroDriftMode", U(&sh)) == 1, "GetGyroscopeZeroDriftMode: Standard");
    CHECK(CALL("hid.public.StopSixAxisSensor", U(&sh)) == 0, "StopSixAxisSensor");
    CHECK((int32_t)CALL("hid.GetVibrationDeviceHandles", U(vh), 2, U(&pid), style) == 2, "vibration handles");
    uint32_t info[2] = {9, 9};
    float zero_value[4] = {0, 160, 0, 320};
    CHECK(CALL("hid.public.InitializeVibrationDevice", U(&vh[0])) == 0, "InitializeVibrationDevice");
    CHECK(CALL("hid.public.GetVibrationDeviceInfo", U(info), U(&vh[0])) == 0 && info[0] == 1 && info[1] == 1,
          "GetVibrationDeviceInfo: type %u side %u", info[0], info[1]);
    CHECK(CALL("hid.public.SendVibrationValue", U(&vh[0]), U(zero_value)) == 0, "SendVibrationValue");

    // AudioOut without a device (GALAXY_AUDIO=none): the host's clock releases a 25 ms buffer after it starts
    char *keep_audio = cfg_get("GALAXY_AUDIO") ? strdup(cfg_get("GALAXY_AUDIO")) : NULL;
    set_env("GALAXY_AUDIO", "none");
    uint8_t param[8], *out = guest_alloc(0x40), *pcm = guest_alloc(4800);
    uint64_t aev = U(guest_alloc(0x100)), dev_ev = U(guest_alloc(0x100));
    uint64_t *buf = guest_alloc(0x28);
    memset(param, 0x55, sizeof param);
    CALL("audio.InitializeAudioOutParameter", U(param));
    CHECK(!memcmp(param, "\0\0\0\0\0\0\0\0", 8), "AudioOutParameter defaults");
    CHECK(CALL("audio.OpenDefaultAudioOut", U(out), aev, U(param)) == 0, "OpenDefaultAudioOut");
    memset(pcm, 0, 4800);
    CALL("audio.SetAudioOutBufferInfo", U(buf), U(pcm), 4800, 4800);
    CHECK(CALL("audio.GetAudioOutBufferDataPointer", U(buf)) == U(pcm), "GetAudioOutBufferDataPointer");
    CHECK((uint8_t)CALL("audio.AppendAudioOutBuffer", U(out), U(buf)) == 1, "AppendAudioOutBuffer");
    CHECK(CALL("audio.StartAudioOut", U(out)) == 0, "StartAudioOut");
    uint64_t got = 0;
    for (int i = 0; i < 100 && !got; i++) {
        plat_sleep_ms(5);
        got = CALL("audio.GetReleasedAudioOutBuffer", U(out));
    }
    CHECK(got == U(buf), "the buffer was not released within 500 ms (%#llx)", (unsigned long long)got);
    CHECK((uint8_t)rt_call(gc, try_wait, 1, aev) == 1, "the AudioOut event is signalled when a buffer is released");
    CALL("audio.StopAudioOut", U(out));
    CALL("audio.CloseAudioOut", U(out));
    set_env("GALAXY_AUDIO", keep_audio);
    free(keep_audio);
    CHECK(CALL("audio.AcquireAudioDeviceNotificationForOutput", dev_ev) == 0, "AcquireAudioDeviceNotificationForOutput");
    CHECK(CALL("audio.GetActiveAudioDeviceChannelCountForOutput", 0) == 2, "two output channels");
    CHECK(CALL("audio.SetAudioDeviceOutputVolume", U("MainAudioOut"), 0) == 0, "SetAudioDeviceOutputVolume");
    printf("galaxy: account, oe exit-request and recording, nfp unmount, hid hold type, assignment, style event, touch, "
           "public six-axis and vibration names, AudioOut open/append/release/close without a device\n");
}

// ---- the menu's input gate: Minus+Plus is consumed, a menu that is open leaves the game a neutral pad
static void probe_menu_gate(void) {
    const uint64_t minus = 1ull << 11, plus = 1ull << 10, a = 1ull;
    int held = 0;
    int32_t st[4] = {100, -200, 300, -400};
    uint64_t b = minus | a;   // Minus alone, a frame before Plus: reaches the guest unchanged
    int t1 = input_menu_gate(&held, 0, &b, st);
    CHECK(!t1 && b == (minus | a) && st[0] == 100 && st[3] == -400 && !held, "Minus alone changed: toggle %d buttons %#llx", t1,
          (unsigned long long)b);
    b = minus | plus | a;     // both down: the guest sees neither, the menu toggles once
    int t2 = input_menu_gate(&held, 0, &b, st);
    CHECK(t2 == 1 && b == a && held, "Minus+Plus: toggle %d buttons %#llx", t2, (unsigned long long)b);
    b = minus | plus;         // still held with the menu open: no second toggle, a neutral pad
    int t3 = input_menu_gate(&held, 1, &b, st);
    CHECK(!t3 && b == 0 && st[0] == 0 && st[1] == 0 && st[2] == 0 && st[3] == 0, "menu open: toggle %d buttons %#llx", t3,
          (unsigned long long)b);
    b = a | plus; st[0] = 5;  // the menu is open and the pad is neutral whatever is pressed
    input_menu_gate(&held, 1, &b, st);
    CHECK(b == 0 && st[0] == 0, "an open menu left buttons %#llx", (unsigned long long)b);
    b = 0;                    // released, then pressed again toggles again
    input_menu_gate(&held, 0, &b, st);
    b = minus | plus;
    CHECK(input_menu_gate(&held, 0, &b, st) == 1, "the second hold did not toggle");
    // Plus released first while Minus is still down: Minus must not leak; a new Minus press after both are up passes
    held = 0;
    b = minus | plus;
    input_menu_gate(&held, 0, &b, st);
    b = minus;
    int t4 = input_menu_gate(&held, 0, &b, st);
    CHECK(!t4 && b == 0 && held, "Minus left down after Plus leaked: buttons %#llx", (unsigned long long)b);
    b = 0;
    input_menu_gate(&held, 0, &b, st);
    b = minus | a;
    int t5 = input_menu_gate(&held, 0, &b, st);
    CHECK(!t5 && b == (minus | a) && !held, "Minus after the release did not pass: buttons %#llx", (unsigned long long)b);
    printf("menu gate: Minus alone passes, Minus+Plus is consumed and toggles once per hold, an open menu gives a neutral pad\n");
}

// ---- the selected physical gamepad's timed Start/Back gate (no wall-clock waits)
static void probe_fullscreen_hold(void) {
    const uint64_t minus = 1ull << 11, plus = 1ull << 10, a = 1ull;
    InputHoldGate gate = {0};
    uint64_t b = 0;
    input_hold_gate(&gate, 1, 0, &b);   // connected and initially neutral
    b = minus | a;
    CHECK(!input_hold_gate(&gate, 1, 1, &b) && b == (minus | a), "Select alone must pass");
    b = plus;
    CHECK(!input_hold_gate(&gate, 1, 2, &b) && b == plus, "Start alone must pass");
    b = minus | plus | a;
    CHECK(!input_hold_gate(&gate, 1, 10, &b) && b == a, "a fresh chord is consumed without immediately toggling");
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 1, 500000009, &b) && !b, "499999999 ns is too short");
    b = minus | plus;
    CHECK(input_hold_gate(&gate, 1, 500000010, &b) == 1 && !b, "500000000 ns toggles once");
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 1, 9000000000ull, &b) && !b, "continued hold must not repeat");
    b = minus;
    CHECK(!input_hold_gate(&gate, 1, 9100000000ull, &b) && !b, "partial release must not leak Select");
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 1, 10000000000ull, &b), "partial release must not rearm the chord");
    b = 0;
    input_hold_gate(&gate, 1, 11000000000ull, &b);
    b = plus;
    CHECK(!input_hold_gate(&gate, 1, 11000000001ull, &b) && b == plus, "Start works after full release");
    b = minus | plus;
    input_hold_gate(&gate, 1, 12000000000ull, &b);
    b = minus;   // interrupted before the threshold; repress must get a fresh full half-second
    input_hold_gate(&gate, 1, 12200000000ull, &b);
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 1, 12400000000ull, &b), "interrupted hold restarts its timer");
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 1, 12899999999ull, &b), "restarted hold is not due at 499999999 ns");
    b = minus | plus;
    CHECK(input_hold_gate(&gate, 1, 12900000000ull, &b) == 1, "restarted hold becomes due at 500 ms");
    // Switching to another pad, even one already holding both, requires a release on that device.
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 2, 14000000000ull, &b) && !b, "device switch cannot inherit a hold");
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 2, 15000000000ull, &b), "new device already holding chord must release first");
    b = 0;
    input_hold_gate(&gate, 2, 16000000000ull, &b);
    b = minus | plus;
    input_hold_gate(&gate, 2, 17000000000ull, &b);
    b = minus | plus;
    CHECK(input_hold_gate(&gate, 2, 17500000000ull, &b) == 1, "new device rearms after full release");
    b = 0;
    input_hold_gate(&gate, 0, 18000000000ull, &b);
    b = minus | plus;
    CHECK(!input_hold_gate(&gate, 3, 19000000000ull, &b), "reconnection does not revive an old hold");
    printf("fullscreen hold: exact 500 ms threshold, single activation, full release, interrupted hold, device switch and reconnect passed\n");
}


static void probe_menu_text(void) {
    static const char *const langs[] = {"en", "ja", "fr", "de", "it", "es", "nl", "pt", "ru", "zh-Hans", "zh-Hant", "ko", "pt-BR"};
    for (int id = UI_MENU_FIRST; id <= UI_MENU_LAST_ID; id++) {
        CHECK(ui_text_defined("en", (UiTextId)id) && ui_text_defined("ru", (UiTextId)id) &&
              ui_text_defined("zh-Hans", (UiTextId)id), "menu text id %d lacks en, ru or zh-Hans", id);
        CHECK(*ui_text_in("en", (UiTextId)id) && *ui_text_in("ru", (UiTextId)id) &&
              *ui_text_in("zh-Hans", (UiTextId)id), "menu text id %d is empty", id);
        // the description pane keeps the whole text and a note after it (option_rows.cpp desc_set)
        CHECK(strlen(ui_text_in("en", (UiTextId)id)) + 256 < UI_DESC_BYTES &&
              strlen(ui_text_in("ru", (UiTextId)id)) + 256 < UI_DESC_BYTES &&
              strlen(ui_text_in("zh-Hans", (UiTextId)id)) + 256 < UI_DESC_BYTES, "menu text id %d is too long for the "
              "description pane", id);
    }
    CHECK(!ui_text_defined("en", UI_TEXT_COUNT) && !*ui_text_in("ru", UI_TEXT_COUNT), "an id past the catalog gives text");
    // other languages fall back to English for the menu, and keep their own keyboard texts
    CHECK(!strcmp(ui_text_in("ja", UI_MENU_CONTINUE), ui_text_in("en", UI_MENU_CONTINUE)), "ja menu text is not English");
    CHECK(!strcmp(ui_text_in("zh-Hant", UI_MENU_CONTINUE), ui_text_in("en", UI_MENU_CONTINUE)),
          "zh-Hant menu text is not English yet");
    CHECK(!strcmp(ui_text_in("ru", UI_SWKBD_OK), "ОК") && !strcmp(ui_text_in("de", UI_SWKBD_CANCEL), "Abbrechen") &&
          !strcmp(ui_text_in("en", UI_SWKBD_OK), "OK"), "keyboard texts changed");
    // language names: the same string in every row
    for (int id = UI_MENU_LANGNAME_EN; id <= UI_MENU_LANGNAME_PL; id++)
        for (size_t i = 1; i < sizeof langs / sizeof *langs; i++)
            CHECK(!strcmp(ui_text_in(langs[i], (UiTextId)id), ui_text_in("en", (UiTextId)id)), "language name %d differs in %s", id, langs[i]);
    CHECK(!strcmp(ui_text_in("en", UI_MENU_LANGNAME_RU), "Русский"), "Russian is not shown as Russian");
    // the overlay formats keep their conversions
    CHECK(strstr(ui_text_in("ru", UI_MENU_OV_GAME_PCT), "%.0f%%") && strstr(ui_text_in("ru", UI_MENU_OV_MAX_MS), "%.1f"),
          "overlay format lost its conversion");
    CHECK(strstr(ui_text_in("zh-Hans", UI_MENU_OV_GAME_PCT), "%.0f%%") &&
          strstr(ui_text_in("zh-Hans", UI_MENU_OV_FMT_SIZE), "%u"), "a Chinese format lost its conversion");
    // menu_text follows the setting live
    cfg_set("GALAXY_MENU_LANG", "ru");
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in("ru", UI_MENU_CONTINUE), "menu_text ignores MENU_LANG=ru");
    cfg_set("GALAXY_MENU_LANG", "en");
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in("en", UI_MENU_CONTINUE), "menu_text did not follow MENU_LANG=en");
    cfg_set("GALAXY_MENU_LANG", "zh-Hans");
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in("zh-Hans", UI_MENU_CONTINUE),
          "menu_text did not follow MENU_LANG=zh-Hans");
    cfg_set("GALAXY_MENU_LANG", "pt-BR");
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in("pt-BR", UI_MENU_CONTINUE),
          "menu_text did not follow MENU_LANG=pt-BR");
    cfg_set("GALAXY_MENU_LANG", "");
    const char *sys = plat_ui_language();
    const char *auto_lang = !strncmp(sys, "ru", 2) ? "ru" : !strncmp(sys, "zh", 2) ? "zh-Hans"
                          : !strncmp(sys, "pt", 2) ? "pt-BR" : "en";
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in(auto_lang, UI_MENU_CONTINUE),
          "menu_text auto ignores the system language");
}

static void probe_main(Cpu *c) {
    gc = c;
    probe_oe();
    probe_messages();
    probe_applet();
    probe_account();
    probe_time();
    probe_input();
    probe_media_gfx();
    probe_menu_text();
    probe_menu_gate();
    probe_fullscreen_hold();
}

// ---- child processes
// Runs this executable again with the same command line and GALAXY_PROBE_SERVICES_CHILD=<mode>; its stdout and stderr
// into out. Returns the exit code.
static uint32_t run_child(const char *mode, const char *env, char *out, size_t cap) {
    char name[64] = "";
    const char *eq = env ? strchr(env, '=') : NULL;
    if (eq) snprintf(name, sizeof name, "%.*s", (int)(eq - env), env), plat_setenv(name, eq + 1);
    int code = plat_run_self(CHILD_ENV, mode, out, cap, 0);
    if (eq) plat_setenv(name, NULL);
    if (code < 0) rt_fatal("probe-services: cannot start the %s child", mode);
    return (uint32_t)code;
}

static const char *child_mode;

static void child_main(Cpu *c) {
    gc = c;
    if (!strcmp(child_mode, "uid")) {
        uint64_t h[3] = {0}, uid[2] = {0};
        CALL("account.Initialize", 0);
        uint8_t opened = (uint8_t)CALL("account.TryOpenPreselectedUser", U(h));
        uint32_t r = (uint32_t)CALL("account.GetUserId", U(uid), U(h));
        printf("child uid %016llx%016llx (open %u, result %#x)\n", (unsigned long long)uid[1], (unsigned long long)uid[0],
               opened, r);
        return;
    }
    rt_fatal("probe-services: unknown child case %s", child_mode);
}

static int run_as_child(const char *mode) {
    child_mode = mode;
    bind_addresses();
    hostfn_seal();
    kern_run_on_guest_main(child_main);
    return 0;
}

static void probe_children(void) {
    static char out[16384];
    uint32_t code = run_child("uid", NULL, out, sizeof out);
    unsigned long long hi = 0, lo = 0;
    const char *p = strstr(out, "child uid ");
    int parsed = p && sscanf(p + 10, "%16llx%16llx", &hi, &lo) == 2;
    int same = parsed && code == 0 && hi == probe_uid[1] && lo == probe_uid[0];
    CHECK(same, "the second run's account UID differs (exit %u): %s", code, out);
    printf("account: UID %016llx%016llx in %s/account.uid, the same in a second run: %s\n",
           (unsigned long long)probe_uid[1], (unsigned long long)probe_uid[0], rt_config()->profile, same ? "yes" : "NO");

}

int probe_services(void) {
    const char *child = getenv(CHILD_ENV);
    if (child && *child) return run_as_child(child);
    ldr_load(rt_config()->exefs);

    // Names bound by the loader: each override and observer probed here must match a relocation.
    int bound = 0, obs_bound = 0;
    for (int i = 0; i < 4096; i++) {
        const char *n = hostfn_name(RT_HOSTFN_BASE + 16ull * (uint64_t)i);
        if (!n) break;
        for (int k = 0; k < NOV; k++)
            if (!strcmp(ovs[k].name, n) && !ovs[k].bound) ovs[k].bound = 1, bound++;
        for (int k = 0; k < NOBS; k++)
            if (!strcmp(observers[k], n)) obs_bound++;
    }
    for (int k = 0; k < NOV; k++)
        CHECK(ovs[k].bound, "override %s matches no relocation", ovs[k].name);
    for (int k = 0; k < NOBS; k++) CHECK(hostfn_observer(observers[k]), "observer %s is not linked", observers[k]);
    CHECK(obs_bound == NOBS, "%d of %d observers match a JUMP_SLOT", obs_bound, NOBS);

    // Every linked override is either probed here or belongs to another probe or owner (nn::fs: fs probe, fibers: kernel probe,
    // memcpy: the graphics write-back in nvn_api_core.c).
    int linked = hostfn_table_size(0), others = 0;
    for (int i = 0; i < linked; i++) {
        const char *n = hostfn_table_name(0, i);
        int mine = 0;
        for (int k = 0; k < NOV; k++) mine |= !strcmp(ovs[k].name, n);
        // vk* belong to vk_guest.c (the game's Vulkan, checked by the validation layer in game runs); movie:: to
        // ov_movie_media.c; setjmp/longjmp to the kernel probe
        int theirs = !strncmp(n, "_ZN2nn2fs", 9) || !strncmp(n, "_ZN5movie", 9) || !strncmp(n, "_ZNK5movie", 10) ||
                     !strncmp(n, "vk", 2) || !strcmp(n, "longjmp") || !strcmp(n, "_longjmp") || !strcmp(n, "memcpy") ||
                     !strcmp(n, KERN_SYM_INITIALIZE_FIBER) ||
                     !strcmp(n, KERN_SYM_FINALIZE_FIBER) || !strcmp(n, KERN_SYM_SWITCH_TO_FIBER) ||
                     !strcmp(n, KERN_SYM_GET_CURRENT_FIBER);
        others += theirs;
        CHECK(mine || theirs, "override %s is linked but not probed", n);
    }
    printf("bound: %d of %d overrides and %d of %d observers match relocations of the loaded modules\n", bound, NOV,
           obs_bound, NOBS);

    bind_addresses();
    hostfn_seal();
    kern_run_on_guest_main(probe_main);
    probe_children();

    int called = 0;
    for (int k = 0; k < NOV; k++) {
        called += ovs[k].calls > 0;
        CHECK(ovs[k].calls > 0, "override %s was not called", ovs[k].key);
    }
    printf("called: %d of %d overrides through rt_dispatch; %d other overrides belong to the kernel, fs, movie and Vulkan paths\n",
           called, NOV, others);
    printf("overrides %d, observers %d\n", linked, hostfn_table_size(1));
    if (failures) {
        printf("probe-services: FAILED (%d of %d checks)\n", failures, checks);
        return 1;
    }
    printf("probe-services: passed\n");
    return 0;
}
