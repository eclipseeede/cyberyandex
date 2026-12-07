module YandexWave

import RadioXL.*

public class YandexWavePollCallback extends DelayCallback {
  public let sync: wref<YandexWaveRadioSync>;
  public let generation: Int32;

  public func Call() -> Void {
    if IsDefined(this.sync) {
      this.sync.OnPollTick(this.generation);
    }
  }
}

public class YandexWaveRadioSync extends ScriptableService {
  private let m_keyRegistered: Bool;
  private let m_stationActive: Bool;
  private let m_generation: Int32;
  private let m_trackKey: CName;
  private let m_hasRevision: Bool;
  private let m_lastRevision: Uint64;
  private let m_lastArtist: String;
  private let m_lastTitle: String;
  private let m_lastStatus: Int32;
  private let m_lastError: String;
  private let m_combatRadioMode: Bool;
  private let m_savedMusicVolume: Int32;
  private let m_appliedMixOverride: Bool;

  public final static func Get() -> ref<YandexWaveRadioSync> {
    return GameInstance.GetScriptableServiceContainer()
      .GetService(n"YandexWave.YandexWaveRadioSync") as YandexWaveRadioSync;
  }

  public func IsCombatRadioMode() -> Bool {
    return this.m_combatRadioMode;
  }

  public func ToggleCombatRadioMode() -> Bool {
    this.m_combatRadioMode = !this.m_combatRadioMode;
    YandexWaveBridge.SetCombatRadioSaved(this.m_combatRadioMode);
    let gi = GetGameInstance();
    if !this.IsPreGame() {
      this.ApplyCombatRadioAudio(gi);
      YandexWaveHudToast.ShowAction(
        gi,
        this.m_combatRadioMode
          ? "Моя волна — Радио в бою: ВКЛ (фоновая музыка отключена)"
          : "Моя волна — Радио в бою: ВЫКЛ"
      );
    }
    return this.m_combatRadioMode;
  }

  private cb func OnLoad() {
    this.m_lastStatus = -1;
    this.m_savedMusicVolume = -1;
    let cb = GameInstance.GetCallbackSystem();
    this.SetForever(cb.RegisterCallback(n"Session/Ready", this, n"OnSessionReady"));
    this.SetForever(cb.RegisterCallback(n"Session/BeforeEnd", this, n"OnSessionBeforeEnd"));
    this.SetForever(cb.RegisterCallback(n"RadioXL/Ready", this, n"OnRadioXLReady", true));
    this.SetForever(cb.RegisterCallback(n"RadioXL/StationChanged", this, n"OnStationChanged"));
    this.SetForever(cb.RegisterCallback(n"RadioXL/RadioPower", this, n"OnRadioPower"));
  }

  private cb func OnSessionBeforeEnd(event: ref<GameSessionEvent>) {
    this.m_combatRadioMode = false;
    this.DeactivateStation();
  }

  private cb func OnSessionReady(event: ref<GameSessionEvent>) {
    this.EnsureKeyRegistered();
    if this.IsPreGame() {
      this.DeactivateStation();
      return;
    }

    let gi = GetGameInstance();
    let active: Bool = this.ComputeStationActive(gi);
    if NotEquals(active, this.m_stationActive) {
      this.m_stationActive = active;
      YandexWaveBridge.SetStationActive(active);
    }

    if this.m_stationActive {
      this.BeginStationPolling(gi);
    } else {
      this.m_generation += 1;
      this.ResetTrackCache();
    }
    this.m_combatRadioMode = YandexWaveBridge.GetCombatRadioSaved();
    this.ApplyCombatRadioAudio(gi);
  }

  private cb func OnRadioXLReady(event: ref<RadioXLReadyEvent>) {
    this.ResolveTrackKey();
    if this.IsPreGame() {
      return;
    }
    this.SyncStationState(GetGameInstance());
  }

  private cb func OnStationChanged(event: ref<RadioXLStationChangedEvent>) {
    if this.IsPreGame() {
      return;
    }
    this.SyncStationState(GetGameInstance());
  }

  private cb func OnRadioPower(event: ref<RadioXLRadioPowerEvent>) {
    if this.IsPreGame() {
      return;
    }
    this.SyncStationState(GetGameInstance());
  }

  public func OnPollTick(generation: Int32) -> Void {
    if generation != this.m_generation || !this.m_stationActive || this.IsPreGame() {
      return;
    }
    let gi = GetGameInstance();
    if !this.ComputeStationActive(gi) {
      this.DeactivateStation();
      return;
    }
    this.SyncTrackMetadata(gi);
    this.ArmPoll(gi, generation);
  }

  private cb func OnKey(event: ref<KeyInputEvent>) {
    if NotEquals(event.GetAction(), EInputAction.IACT_Press) {
      return;
    }
    let key: EInputKey = event.GetKey();
    if NotEquals(key, EInputKey.IK_F6)
      && NotEquals(key, EInputKey.IK_F7)
      && NotEquals(key, EInputKey.IK_F8) {
      return;
    }
    if this.IsPreGame() {
      return;
    }
    let gi = GetGameInstance();
    if this.IsInMenu(gi) {
      return;
    }

    if Equals(key, EInputKey.IK_F7) {
      this.ToggleCombatRadioMode();
      return;
    }

    if !YandexWaveBridge.IsStationActive() {
      return;
    }

    let status: Int32 = YandexWaveBridge.GetStatusCode();
    let hasTrack: Bool = StrLen(YandexWaveBridge.GetTrackTitle()) > 0 || StrLen(YandexWaveBridge.GetTrackArtist()) > 0;
    let blockedMsg: String = this.ActionErrorText(status, hasTrack);

    if Equals(key, EInputKey.IK_F6) {
      let wasLiked: Bool = YandexWaveBridge.IsLiked();
      YandexWaveBridge.ToggleLike();
      let nowLiked: Bool = YandexWaveBridge.IsLiked();
      if NotEquals(nowLiked, wasLiked) {
        YandexWaveHudToast.ShowAction(gi, nowLiked ? "Моя волна — Лайк" : "Моя волна — Лайк снят");
      } else if StrLen(blockedMsg) > 0 {
        YandexWaveHudToast.ShowAction(gi, blockedMsg);
      } else {
        YandexWaveHudToast.ShowAction(gi, nowLiked ? "Моя волна — Лайк" : "Моя волна — Лайк снят");
      }
      return;
    }

    if Equals(key, EInputKey.IK_F8) {
      YandexWaveBridge.Skip();
      YandexWaveHudToast.ShowAction(gi, StrLen(blockedMsg) > 0 ? blockedMsg : "Моя волна — Следующий трек");
      return;
    }
  }

  private func ActionErrorText(status: Int32, hasTrack: Bool) -> String {
    let isFatalAuth: Bool = status == 2 || status == 3;
    if !isFatalAuth && hasTrack {
      return "";
    }
    let errMsg: String = YandexWaveBridge.GetErrorMessage();
    let isErrorStatus: Bool = isFatalAuth || status == 4;
    let detail: String = isErrorStatus && StrLen(errMsg) > 0 ? errMsg : YandexWaveLabels.StatusLabel(status);
    return "Моя волна — " + detail;
  }

  private func SetForever(handler: ref<CallbackSystemHandler>) -> Void {
    if IsDefined(handler) {
      handler.SetLifetime(CallbackLifetime.Forever);
    }
  }

  private func EnsureKeyRegistered() -> Void {
    if this.m_keyRegistered {
      return;
    }
    this.m_keyRegistered = true;
    this.SetForever(GameInstance.GetCallbackSystem().RegisterCallback(n"Input/Key", this, n"OnKey", true));
  }

  private func IsPreGame() -> Bool {
    let reqs = GameInstance.GetSystemRequestsHandler();
    return IsDefined(reqs) && reqs.IsPreGame();
  }

  private func IsInMenu(gi: GameInstance) -> Bool {
    let defs = GetAllBlackboardDefs();
    let boards = GameInstance.GetBlackboardSystem(gi);
    let ui = boards.Get(defs.UI_System);
    if IsDefined(ui) && ui.GetBool(defs.UI_System.IsInMenu) {
      return true;
    }
    let photo = boards.Get(defs.PhotoMode);
    if IsDefined(photo) && photo.GetBool(defs.PhotoMode.IsActive) {
      return true;
    }
    return false;
  }

  private func ComputeStationActive(gi: GameInstance) -> Bool {
    let deck = RadioXLDeck.Get();
    if !IsDefined(deck) {
      return false;
    }
    let r = deck.Receiver(gi);
    if !r.IsValid() {
      return false;
    }
    if Equals(RadioXLEvents.KindOf(gi, r), RadioXLReceiverKind.None) {
      return false;
    }
    return Equals(r.station.name, YandexWaveLabels.StationCName());
  }

  private func SyncStationState(gi: GameInstance) -> Void {
    let active: Bool = this.ComputeStationActive(gi);
    if Equals(active, this.m_stationActive) {
      return;
    }
    if active {
      this.m_stationActive = true;
      YandexWaveBridge.SetStationActive(true);
      this.BeginStationPolling(gi);
      this.ApplyCombatRadioAudio(gi);
    } else {
      this.DeactivateStation();
    }
  }

  private func BeginStationPolling(gi: GameInstance) -> Void {
    this.m_generation += 1;
    this.ResetTrackCache();
    this.SyncTrackMetadata(gi);
    this.ArmPoll(gi, this.m_generation);
  }

  private func DeactivateStation() -> Void {
    this.m_generation += 1;
    this.ResetTrackCache();
    if this.m_stationActive {
      this.m_stationActive = false;
      YandexWaveBridge.SetStationActive(false);
    }
    this.ApplyCombatRadioAudio(GetGameInstance());
  }

  private func ApplyCombatRadioAudio(gi: GameInstance) -> Void {
    // Stay active across combat, quests, safe zones, clubs, calls, scenes, menus, and swimming
    // for the whole time Combat Radio Mode is toggled ON (restored cleanly on toggle OFF or session end).
    let wantCombatRadio: Bool = this.m_combatRadioMode && !this.IsPreGame();
    if wantCombatRadio {
      // 1. Lift all 6 RadioXL PocketRadio situation mutes (quests, safe areas, clubs, driving scenes, scenes, calls)
      RadioXLAPI.SetSituationMuted(RadioXLSituation.Quests, false);
      RadioXLAPI.SetSituationMuted(RadioXLSituation.SafeAreas, false);
      RadioXLAPI.SetSituationMuted(RadioXLSituation.Clubs, false);
      RadioXLAPI.SetSituationMuted(RadioXLSituation.DrivingScenes, false);
      RadioXLAPI.SetSituationMuted(RadioXLSituation.Scenes, false);
      RadioXLAPI.SetSituationMuted(RadioXLSituation.Calls, false);
      RadioXLRestrictions.Refresh();
      let player = GetPlayer(gi);
      if IsDefined(player) {
        let pocket = player.GetPocketRadio();
        if IsDefined(pocket) {
          pocket.YandexWaveClearRestrictions();
        }
      }

      // 2. Lift all 7 Wwise radio mix switches (combat music, police, voices, megabuilding, menus, pause, popups)
      RadioXLAPI.SetMixMuted(RadioXLMix.CombatMusic, false);
      RadioXLAPI.SetMixMuted(RadioXLMix.PoliceMusic, false);
      RadioXLAPI.SetMixMuted(RadioXLMix.Voices, false);
      RadioXLAPI.SetMixMuted(RadioXLMix.Megabuilding, false);
      RadioXLAPI.SetMixMuted(RadioXLMix.Menus, false);
      RadioXLAPI.SetMixMuted(RadioXLMix.PauseMenu, false);
      RadioXLAPI.SetMixMuted(RadioXLMix.Popups, false);
      let s: Int32 = 0;
      while s <= 6 {
        RadioXL_SetMixSwitch(s, false);
        s += 1;
      }
      this.m_appliedMixOverride = true;

      // 3. Mute game background/combat/quest music volume (ConfigVarInt 0..100)
      let settings = GameInstance.GetSettingsSystem(gi);
      if IsDefined(settings) {
        let musicVar = settings.GetVar(n"/audio/volume", n"MusicVolume") as ConfigVarInt;
        if IsDefined(musicVar) {
          let cur: Int32 = musicVar.GetValue();
          if this.m_savedMusicVolume < 0 {
            this.m_savedMusicVolume = cur;
          }
          if cur > 0 {
            musicVar.SetValue(0);
            settings.ConfirmChanges();
          }
        }
      }
    } else {
      if this.m_appliedMixOverride {
        RadioXLAPI.SetSituationMuted(RadioXLSituation.Quests, true);
        RadioXLAPI.SetSituationMuted(RadioXLSituation.SafeAreas, true);
        RadioXLAPI.SetSituationMuted(RadioXLSituation.Clubs, true);
        RadioXLAPI.SetSituationMuted(RadioXLSituation.DrivingScenes, true);
        RadioXLAPI.SetSituationMuted(RadioXLSituation.Scenes, true);
        RadioXLAPI.SetSituationMuted(RadioXLSituation.Calls, true);
        RadioXLRestrictions.Refresh();

        RadioXLAPI.SetMixMuted(RadioXLMix.CombatMusic, true);
        RadioXLAPI.SetMixMuted(RadioXLMix.PoliceMusic, true);
        RadioXLAPI.SetMixMuted(RadioXLMix.Voices, true);
        RadioXLAPI.SetMixMuted(RadioXLMix.Megabuilding, true);
        RadioXLAPI.SetMixMuted(RadioXLMix.Menus, true);
        RadioXLAPI.SetMixMuted(RadioXLMix.PauseMenu, true);
        RadioXLAPI.SetMixMuted(RadioXLMix.Popups, true);
        let s: Int32 = 0;
        while s <= 6 {
          RadioXL_SetMixSwitch(s, true);
          s += 1;
        }
        this.m_appliedMixOverride = false;
      }
      if this.m_savedMusicVolume >= 0 {
        let settings = GameInstance.GetSettingsSystem(gi);
        if IsDefined(settings) {
          let musicVar = settings.GetVar(n"/audio/volume", n"MusicVolume") as ConfigVarInt;
          if IsDefined(musicVar) {
            musicVar.SetValue(this.m_savedMusicVolume);
            settings.ConfirmChanges();
          }
        }
        this.m_savedMusicVolume = -1;
      }
    }
  }

  private func ResetTrackCache() -> Void {
    this.m_hasRevision = false;
    this.m_lastRevision = 0ul;
    this.m_lastArtist = "";
    this.m_lastTitle = "";
    this.m_lastStatus = -1;
    this.m_lastError = "";
  }

  private func ResolveTrackKey() -> CName {
    if IsNameValid(this.m_trackKey) {
      return this.m_trackKey;
    }
    let target: CName = YandexWaveLabels.StationCName();
    let count: Int32 = RadioXL_StationCount();
    let i: Int32 = 0;
    while i < count {
      if Equals(RadioXL_StationName(i), target) {
        if RadioXL_StationTrackCount(i) > 0 {
          this.m_trackKey = RadioXL_StationTrackKey(i, 0);
        }
        return this.m_trackKey;
      }
      i += 1;
    }
    return n"";
  }

  private func SyncTrackMetadata(gi: GameInstance) -> Void {
    let rev: Uint64 = YandexWaveBridge.GetStateRevision();
    if this.m_hasRevision && rev == this.m_lastRevision {
      return;
    }
    this.m_hasRevision = true;
    this.m_lastRevision = rev;

    let trackKey: CName = this.ResolveTrackKey();
    let artist: String = YandexWaveBridge.GetTrackArtist();
    let title: String = YandexWaveBridge.GetTrackTitle();
    let status: Int32 = YandexWaveBridge.GetStatusCode();
    let errMsg: String = YandexWaveBridge.GetErrorMessage();

    let trackChanged: Bool = NotEquals(artist, this.m_lastArtist) || NotEquals(title, this.m_lastTitle);
    let hasTrack: Bool = StrLen(artist) > 0 || StrLen(title) > 0;
    let isErrorStatus: Bool = status == 2 || status == 3 || status == 4;
    let displayError: String = isErrorStatus
      ? (StrLen(errMsg) > 0 ? errMsg : YandexWaveLabels.StatusLabel(status))
      : "";
    let errorChanged: Bool = isErrorStatus && (status != this.m_lastStatus || NotEquals(displayError, this.m_lastError));

    if hasTrack {
      if trackChanged {
        this.m_lastArtist = artist;
        this.m_lastTitle = title;
        YandexWaveHudToast.ShowTrack(gi, trackKey, artist, title);
      }
      if errorChanged {
        RadioXLNotify.Line(gi, "Моя волна\n" + displayError);
      }
      this.m_lastStatus = status;
      this.m_lastError = isErrorStatus ? displayError : errMsg;
      return;
    }

    this.m_lastArtist = artist;
    this.m_lastTitle = title;

    if isErrorStatus {
      if errorChanged {
        this.m_lastStatus = status;
        this.m_lastError = displayError;
        if IsNameValid(trackKey) {
          RadioXL_SetText(NameToString(trackKey), displayError);
        }
        RadioXLNotify.Line(gi, "Моя волна\n" + displayError);
      }
      return;
    }

    if status != this.m_lastStatus {
      this.m_lastStatus = status;
      this.m_lastError = errMsg;
      if IsNameValid(trackKey) {
        RadioXL_SetText(NameToString(trackKey), YandexWaveLabels.StatusLabel(status));
      }
    }
  }

  private func ArmPoll(gi: GameInstance, generation: Int32) -> Void {
    let delay = GameInstance.GetDelaySystem(gi);
    if !IsDefined(delay) {
      return;
    }
    let cb = new YandexWavePollCallback();
    cb.sync = this;
    cb.generation = generation;
    delay.DelayCallback(cb, 0.4, false);
  }
}

// Clear any already-active PocketRadio restrictions (including unmapped ones like Swimming,
// Braindance, Turrets, unlock delay, or quest restriction overwrites) immediately when Combat Radio Mode turns on.
@addMethod(PocketRadio)
public final func YandexWaveClearRestrictions() -> Void {
  let state = RadioXLRestrictions.Get();
  let changed: Bool = this.m_isRestrictionOverwritten || this.m_isConditionRestricted || this.m_isUnlockDelayRestricted;
  this.m_isRestrictionOverwritten = false;
  this.m_isConditionRestricted = false;
  this.m_isUnlockDelayRestricted = false;
  let i: Int32 = 0;
  while i < ArraySize(this.m_restrictions) {
    if this.m_restrictions[i] {
      this.m_restrictions[i] = false;
      changed = true;
    }
    if IsDefined(state) {
      state.Report(i, false);
    }
    i += 1;
  }
  if changed {
    this.UpdateConditionRestricted();
    this.HandleRestrictionStateChanged();
  }
}

// Intercept ALL PocketRadio restrictions (quests, scenes, driving scenes, clubs, safe zones, calls,
// fast-travel locks, swimming, braindance, turrets, custom locks) while Combat Radio Mode is ON,
// still recording the real state in RadioXLRestrictions so toggling OFF restores game behavior.
@wrapMethod(PocketRadio)
public final func HandleRestriction(restriction: PocketRadioRestrictions, restricted: Bool) -> Void {
  let sync = YandexWaveRadioSync.Get();
  if IsDefined(sync) && sync.IsCombatRadioMode() {
    let state = RadioXLRestrictions.Get();
    if IsDefined(state) {
      state.Record(EnumInt(restriction), restricted);
      state.Report(EnumInt(restriction), false);
    }
    this.m_isRestrictionOverwritten = false;
    this.m_isConditionRestricted = false;
    this.m_isUnlockDelayRestricted = false;
    let idx: Int32 = EnumInt(restriction);
    if idx >= 0 && idx < ArraySize(this.m_restrictions) {
      this.m_restrictions[idx] = false;
    }
    return;
  }
  wrappedMethod(restriction, restricted);
}

// Prevent PocketRadio from re-marking itself restricted or starting the unlock-delay mute timer
// during combat/quest transitions while Combat Radio Mode is ON.
@wrapMethod(PocketRadio)
private final func UpdateConditionRestricted() -> Void {
  let sync = YandexWaveRadioSync.Get();
  if IsDefined(sync) && sync.IsCombatRadioMode() {
    this.m_isConditionRestricted = false;
    this.m_isRestrictionOverwritten = false;
    this.m_isUnlockDelayRestricted = false;
    return;
  }
  wrappedMethod();
}

// Prevent PocketRadio from briefly turning off or starting the unlock delay on combat/scene transitions
// while already playing; if it was silenced before F7, allow wrappedMethod() to resume it cleanly.
@wrapMethod(PocketRadio)
private final func HandleRestrictionStateChanged() -> Void {
  let sync = YandexWaveRadioSync.Get();
  if IsDefined(sync) && sync.IsCombatRadioMode() {
    this.m_isConditionRestricted = false;
    this.m_isRestrictionOverwritten = false;
    this.m_isUnlockDelayRestricted = false;
    if this.IsActive() {
      return;
    }
  }
  wrappedMethod();
}

// Also bypass PocketRadio's direct IsRestricted() check (covers m_isRestrictionOverwritten / quest overrides).
@wrapMethod(PocketRadio)
public final const func IsRestricted() -> Bool {
  let sync = YandexWaveRadioSync.Get();
  if IsDefined(sync) && sync.IsCombatRadioMode() {
    return false;
  }
  return wrappedMethod();
}
