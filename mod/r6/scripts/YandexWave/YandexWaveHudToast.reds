module YandexWave

import RadioXL.*

public abstract class YandexWaveHudToast {
  public static func ShowTrack(gi: GameInstance, trackKey: CName, artist: String, title: String) -> Void {
    let formatted: String = YandexWaveLabels.FormatTrackLine(artist, title);
    if IsNameValid(trackKey) {
      RadioXL_SetText(NameToString(trackKey), formatted);
    }
    let popup = RadioXLPopup.Get();
    if IsDefined(popup) {
      popup.Show(gi, trackKey);
    }
    RadioXLNotify.Line(gi, "Моя волна\n" + formatted);
  }

  public static func ShowAction(gi: GameInstance, text: String) -> Void {
    if StrLen(text) == 0 {
      return;
    }
    let message: SimpleScreenMessage;
    message.isShown = true;
    message.duration = 2.5;
    message.message = text;
    let defs = GetAllBlackboardDefs();
    let board = GameInstance.GetBlackboardSystem(gi).Get(defs.UI_Notifications);
    if IsDefined(board) {
      board.SetVariant(defs.UI_Notifications.OnscreenMessage, ToVariant(message), true);
    }
  }
}
