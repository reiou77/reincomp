#pragma once
#include "../game/guest.h"
// The APK's Java SDKs (Adjust analytics here) are not part of the translated
// libraries, and the JNI host does not run Java code. Their C# wrappers
// therefore raise AndroidJavaException, which aborts the caller's async flow
// (e.g. the Terms of Service step after "Yes"). These overrides make each
// wrapper a no-op that returns 0/false/null, as if the SDK were disabled.
// Addresses: global 3.7.1 libil2cpp (SHA-pinned).
#include <atomic>
#include <cstdint>
#include <memory>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "../runtime/runtime.h"

namespace bunker::windows::absent_sdks {

// Synchronous guest call from a host bridge on the current guest thread
// (Pthreads::Run). Set by the bootstrap once the thread host exists.
using GuestCall=std::function<uint64_t(addr_t,const std::vector<addr_t>&)>;
inline GuestCall &Call(){static GuestCall call;return call;}

namespace detail {
inline uint64_t Read64(addr_t a){uint64_t v;std::memcpy(&v,reinterpret_cast<const void*>(a),8);return v;}
inline uint32_t Read32(addr_t a){uint32_t v;std::memcpy(&v,reinterpret_cast<const void*>(a),4);return v;}
}  // namespace detail

// Register before recomp::PublishGuestOverrides().
enum class DeviceReport { OfflineNonce, Unavailable };
inline void AddOverrides(DeviceReport report=DeviceReport::OfflineNonce){
  static const struct {addr_t entry;const char *name;} kNoOps[]={
      {GAME_PC(83fe1fc0),"Adjust$$Awake"},
      {GAME_PC(83fe22dc),"Adjust$$start"},
      {GAME_PC(83fe2350),"Adjust$$OnApplicationPause"},
      {GAME_PC(83fe23d0),"AdjustAndroid$$OnPause"},
      {GAME_PC(83fe24e8),"AdjustAndroid$$OnResume"},
      {GAME_PC(83fe2600),"AdjustAndroid$$Start"},
      {GAME_PC(83fe3810),"Adjust$$trackEvent"},
      {GAME_PC(83fe3884),"AdjustAndroid$$TrackEvent"},
      {GAME_PC(83fe3d88),"Adjust$$setEnabled"},
      {GAME_PC(83fe3dec),"AdjustAndroid$$SetEnabled"},
      {GAME_PC(83fe3ef8),"Adjust$$isEnabled"},
      {GAME_PC(83fe3f54),"AdjustAndroid$$IsEnabled"},
      {GAME_PC(83fe4074),"Adjust$$setOfflineMode"},
      {GAME_PC(83fe40d8),"AdjustAndroid$$SetOfflineMode"},
      {GAME_PC(83fe41e4),"Adjust$$setDeviceToken"},
      {GAME_PC(83fe4248),"AdjustAndroid$$SetDeviceToken"},
      {GAME_PC(83fe4368),"Adjust$$gdprForgetMe"},
      {GAME_PC(83fe43c4),"AdjustAndroid$$GdprForgetMe"},
      {GAME_PC(83fe44b8),"Adjust$$disableThirdPartySharing"},
      {GAME_PC(83fe4514),"AdjustAndroid$$DisableThirdPartySharing"},
      {GAME_PC(83fe4608),"Adjust$$appWillOpenUrl"},
      {GAME_PC(83fe466c),"AdjustAndroid$$AppWillOpenUrl"},
      {GAME_PC(83fe4824),"Adjust$$sendFirstPackages"},
      {GAME_PC(83fe4880),"AdjustAndroid$$SendFirstPackages"},
      {GAME_PC(83fe4998),"Adjust$$addSessionPartnerParameter"},
      {GAME_PC(83fe4a0c),"AdjustAndroid$$AddSessionPartnerParameter"},
      {GAME_PC(83fe4b94),"Adjust$$addSessionCallbackParameter"},
      {GAME_PC(83fe4c08),"AdjustAndroid$$AddSessionCallbackParameter"},
      {GAME_PC(83fe4d90),"Adjust$$removeSessionPartnerParameter"},
      {GAME_PC(83fe4df4),"AdjustAndroid$$RemoveSessionPartnerParameter"},
      {GAME_PC(83fe4f50),"Adjust$$removeSessionCallbackParameter"},
      {GAME_PC(83fe4fb4),"AdjustAndroid$$RemoveSessionCallbackParameter"},
      {GAME_PC(83fe5110),"Adjust$$resetSessionPartnerParameters"},
      {GAME_PC(83fe516c),"AdjustAndroid$$ResetSessionPartnerParameters"},
      {GAME_PC(83fe52f4),"Adjust$$resetSessionCallbackParameters"},
      {GAME_PC(83fe5350),"AdjustAndroid$$ResetSessionCallbackParameters"},
      {GAME_PC(83fe54d8),"Adjust$$trackAdRevenue"},
      {GAME_PC(83fe554c),"AdjustAndroid$$TrackAdRevenue"},
      {GAME_PC(83fe5744),"Adjust$$trackAppStoreSubscription"},
      {GAME_PC(83fe5748),"Adjust$$trackPlayStoreSubscription"},
      {GAME_PC(83fe57ac),"AdjustAndroid$$TrackPlayStoreSubscription"},
      {GAME_PC(83fe5cf4),"Adjust$$trackThirdPartySharing"},
      {GAME_PC(83fe5d58),"AdjustAndroid$$TrackThirdPartySharing"},
      {GAME_PC(83fe61d8),"Adjust$$trackMeasurementConsent"},
      {GAME_PC(83fe623c),"AdjustAndroid$$TrackMeasurementConsent"},
      {GAME_PC(83fe6348),"Adjust$$requestTrackingAuthorizationWithCompletionHandler"},
      {GAME_PC(83fe634c),"Adjust$$updateConversionValue"},
      {GAME_PC(83fe6350),"Adjust$$getAppTrackingAuthorizationStatus"},
      {GAME_PC(83fe6358),"Adjust$$getAdid"},
      {GAME_PC(83fe63b4),"AdjustAndroid$$GetAdid"},
      {GAME_PC(83fe64d4),"Adjust$$getAttribution"},
      {GAME_PC(83fe6530),"AdjustAndroid$$GetAttribution"},
      {GAME_PC(83fe6e34),"Adjust$$getWinAdid"},
      {GAME_PC(83fe6e84),"Adjust$$getIdfa"},
      {GAME_PC(83fe6ed4),"Adjust$$getSdkVersion"},
      {GAME_PC(83fe6f30),"AdjustAndroid$$GetSdkVersion"},
      {GAME_PC(83fe706c),"Adjust$$setReferrer"},
      {GAME_PC(83fe70d0),"AdjustAndroid$$SetReferrer"},
      {GAME_PC(83fe71f0),"Adjust$$getGoogleAdId"},
      {GAME_PC(83fe7254),"AdjustAndroid$$GetGoogleAdId"},
      {GAME_PC(83fe7390),"Adjust$$getAmazonAdId"},
      {GAME_PC(83fe73ec),"AdjustAndroid$$GetAmazonAdId"},
      {GAME_PC(83fe74e8),"Adjust$$SetTestOptions"},
      {GAME_PC(83fe754c),"AdjustAndroid$$SetTestOptions"},
      {GAME_PC(83fe7750),"AdjustAndroid$$IsAppSecretSet"},
      // Game-side helpers that build com.adjust.sdk.AdjustEvent directly.
      {GAME_PC(836175ec),"AdjustUtility$$Initialize"},
      {GAME_PC(83617a14),"AdjustUtility$$TrackEvent"},
      {GAME_PC(83617b74),"AdjustUtility$$TrackPurchaseEvent"},
      {GAME_PC(83617bf4),"AdjustUtility$$TrackPurchaseRevenueEvent"},
      {GAME_PC(83617c54),"AdjustUtility$$TrackStoryEvent"},
      {GAME_PC(83617ddc),"AdjustUtility$$TrackQuestClearEvent"},
      {GAME_PC(83617f64),"AdjustUtility$$TrackDownloadEvent"},
      {GAME_PC(836180ec),"AdjustUtility$$PlayerLevelUpEvent"},
      // com.nekolaboratory.Seeker device probes (UserAuthComposite.DoAuth):
      // false/null reports, which TrList.AddTrJson accepts.
      {GAME_PC(83401d74),"DeviceUtil$$GetIjb"},
      {GAME_PC(83401d7c),"DeviceUtil$$GetHig"},
      {GAME_PC(83401d84),"DeviceUtil$$GetAcs"},
      {GAME_PC(83401fe0),"DeviceUtil$$GetPer"},
      {GAME_PC(83402234),"DeviceUtil$$GetImu"},
      {GAME_PC(83402488),"DeviceUtil$$GetIr"},
      {GAME_PC(834026dc),"DeviceUtil$$GetIda"},
      {GAME_PC(83402930),"DeviceUtil$$GetMsl"},
      {GAME_PC(834029c8),"DeviceUtil$$GetIcs"},
      // Google Play Integrity: the manager wraps a Play Core Java object.
      {GAME_PC(853f7b94),"IntegrityManager$$.ctor"},
      // Firebase Analytics: the desktop FirebaseCppApp has no analytics
      // exports, so FirebaseAnalyticsPINVOKE's type initializer throws and
      // aborts the title flow after the ad-tracking choice. This is the only
      // FirebaseAnalytics entry point the stripped build keeps.
#ifndef REINCOMP_JP
      {0x853e84a0,"FirebaseAnalytics$$SetAnalyticsCollectionEnabled"},
#endif
  };
  for(const auto &row:kNoOps){
    auto hits=std::make_shared<std::atomic<uint32_t>>(0);const char *name=row.name;
    recomp::AddGuestOverride(row.entry,[hits,name](State &s){
      if(hits->fetch_add(1)<4)std::fprintf(stderr,"Absent SDKs: %s skipped\n",name);
      s.gpr.x0.qword=0;});
  }
  std::fprintf(stderr,"Absent SDKs: %zu absent SDK entries are no-ops\n",sizeof(kNoOps)/sizeof(kNoOps[0]));

  // Lilium (com.nekolaboratory.Lilium) device attestation, used by
  // SafetyNet.Lilium(apiKey, nonce) during user auth. AttestListener is an
  // AndroidJavaProxy for a Java interface that does not exist here, so its
  // constructor only stores the callback (field 0x20), and Attest completes
  // through the managed listener. Linux supplies no Android device report.
  recomp::AddGuestOverride(GAME_PC(83615c94),[](State &s){  // SafetyNet.AttestListener..ctor
    const uint64_t callback=s.gpr.x1.qword;
    recomp::WriteGuestMemory(s.gpr.x0.qword+0x20,&callback,sizeof(callback));});
  recomp::AddGuestRedirect(GAME_PC(83615d1c),[report](State &s)->addr_t{  // SafetyNet.Attest(apiKey, nonce, listener)
    std::fprintf(stderr,"Absent SDKs: completing local Lilium callback\n");
    if(report==DeviceReport::Unavailable) s.gpr.x1.qword=0;
    s.gpr.x0.qword=s.gpr.x2.qword;s.gpr.x2.qword=0;
    return GAME_PC(8361614c);});

  // IntegrityManager.RequestIntegrityToken(request): Play services are absent,
  // so return a real IntegrityAsyncOperation<IntegrityTokenResponse> that is
  // already done with an error (IsSuccessful false); DoAuth then omits the
  // token. Mirrors the original prologue: method metadata initialization
  // (0x879a4e5f flag), object allocation and the generic constructor.
  recomp::AddGuestOverride(GAME_PC(853f7ea8),[](State &s){
    using detail::Read32;using detail::Read64;
    auto &call=Call();
    if(!call){std::fprintf(stderr,"Absent SDKs: no guest call runner for Play Integrity\n");std::abort();}
    constexpr addr_t kInitFlag=GAME_PC(879a4e5f);
    if(!(*reinterpret_cast<const volatile uint8_t*>(kInitFlag)&1)){
      call(GAME_PC(825c6f04),{Read32(Read64(GAME_PC(8726c518)))});
      const uint8_t one=1;recomp::WriteGuestMemory(kInitFlag,&one,1);
    }
    const addr_t operation=call(GAME_PC(825c6fcc),{Read64(Read64(GAME_PC(8734eed8)))});
    if(!operation){std::fprintf(stderr,"Absent SDKs: Play Integrity operation allocation failed\n");std::abort();}
    call(GAME_PC(8382d9dc),{operation,Read64(Read64(GAME_PC(87356ae0)))});
    const uint8_t done=1;const int32_t api_not_available=-1;
    recomp::WriteGuestMemory(operation+0x14,&api_not_available,4);  // Error
    recomp::WriteGuestMemory(operation+0x10,&done,1);                // IsDone
    std::fprintf(stderr,"Absent SDKs: Play Integrity answered with API_NOT_AVAILABLE\n");
    s.gpr.x0.qword=operation;});
}

}  // namespace bunker::windows::absent_sdks
