// Native RedLib RTTI bridge to YandexWave.dll (global scope matches RTTI_DEFINE_CLASS(YandexWaveBridge))
// plus pure UI label helpers for Russian station display.

public native class YandexWaveBridge extends IScriptable {
  public static native func GetStateRevision() -> Uint64;
  public static native func GetTrackTitle() -> String;
  public static native func GetTrackArtist() -> String;
  public static native func IsLiked() -> Bool;
  public static native func IsDisliked() -> Bool;
  public static native func GetMoodEnergy() -> String;
  public static native func GetDiversity() -> String;
  public static native func GetLanguage() -> String;
  public static native func GetStatusCode() -> Int32;
  public static native func GetErrorMessage() -> String;
  public static native func IsStationActive() -> Bool;

  public static native func HasToken() -> Bool;
  public static native func GetMaskedToken() -> String;
  public static native func GetTokenActionMessage() -> String;
  public static native func IsUserPaused() -> Bool;
  public static native func GetTrackElapsedSeconds() -> Int32;
  public static native func GetTrackDurationSeconds() -> Int32;
  public static native func GetQueueCount() -> Int32;
  public static native func GetQueueTrackTitle(index: Int32) -> String;
  public static native func GetQueueTrackArtist(index: Int32) -> String;
  public static native func GetQueueTrackDurationSeconds(index: Int32) -> Int32;
  public static native func CanGoPrevious() -> Bool;
  public static native func GetBitrateKbps() -> Int32;
  public static native func GetCombatRadioSaved() -> Bool;
  public static native func GetSourceType() -> String;
  public static native func GetActiveSourceLabel() -> String;
  public static native func GetPlaylistCount() -> Int32;
  public static native func GetPlaylistTitle(index: Int32) -> String;
  public static native func GetPlaylistTrackCount(index: Int32) -> Int32;

  public static native func Skip() -> Void;
  public static native func Previous() -> Void;
  public static native func PlayQueuedTrack(index: Int32) -> Void;
  public static native func ToggleLike() -> Void;
  public static native func Dislike() -> Void;
  public static native func SetWaveSettings(mood: String, diversity: String, language: String) -> Void;
  public static native func SetStationActive(active: Bool) -> Void;
  public static native func ToggleUserPause() -> Void;
  public static native func ToggleBitrate() -> Void;
  public static native func SetCombatRadioSaved(enabled: Bool) -> Void;
  public static native func SetSourceWave() -> Void;
  public static native func SetSourceLikes() -> Void;
  public static native func SelectPlaylist(index: Int32) -> Void;
  public static native func Reconnect() -> Void;
  public static native func OpenTokenBrowser() -> Void;
  public static native func PasteTokenFromClipboard() -> Bool;
}

public abstract class YandexWaveLabels {
  public static func StationCName() -> CName {
    return n"radio_station_yandex_wave";
  }

  public static func FormatTrackLine(artist: String, title: String) -> String {
    let hasArtist: Bool = StrLen(artist) > 0;
    let hasTitle: Bool = StrLen(title) > 0;
    if hasArtist && hasTitle {
      return artist + " — " + title;
    }
    if hasTitle {
      return title;
    }
    if hasArtist {
      return artist;
    }
    return "Моя волна";
  }

  public static func MoodLabel(value: String) -> String {
    if Equals(value, "all") { return "Всё"; }
    if Equals(value, "active") { return "Бодрое"; }
    if Equals(value, "fun") { return "Весёлое"; }
    if Equals(value, "calm") { return "Спокойное"; }
    if Equals(value, "sad") { return "Грустное"; }
    return StrLen(value) > 0 ? value : "Всё";
  }

  public static func DiversityLabel(value: String) -> String {
    if Equals(value, "default") { return "Обычный"; }
    if Equals(value, "favorite") { return "Любимое"; }
    if Equals(value, "popular") { return "Популярное"; }
    if Equals(value, "discover") { return "Незнакомое"; }
    return StrLen(value) > 0 ? value : "Обычный";
  }

  public static func LanguageLabel(value: String) -> String {
    if Equals(value, "any") { return "Любой"; }
    if Equals(value, "russian") { return "Русский"; }
    if Equals(value, "not-russian") { return "Иностранный"; }
    return StrLen(value) > 0 ? value : "Любой";
  }

  public static func StatusLabel(code: Int32) -> String {
    switch code {
      case 0: return "В эфире";
      case 1: return "Загрузка...";
      case 2: return "Нужен OAuth-токен в config.json";
      case 3: return "Ошибка авторизации";
      case 4: return "Нет связи с Яндекс Музыкой";
      case 5: return "Пауза";
    }
    return "Загрузка...";
  }
}
