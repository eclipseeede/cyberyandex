module YandexWave

import RadioXL.*

public class YandexWavePanelClick extends IScriptable {
  public let panel: wref<YandexWaveRadioPanel>;
  public let row: Int32;
  public let col: Int32;

  protected cb func OnRelease(e: ref<inkPointerEvent>) -> Bool {
    if e.IsAction(n"click") && IsDefined(this.panel) {
      this.panel.OnButtonClick(this.row, this.col);
    }
    return true;
  }

  protected cb func OnHoverOver(e: ref<inkPointerEvent>) -> Bool {
    if IsDefined(this.panel) {
      this.panel.OnButtonHover(this.row, this.col, true);
    }
    return false;
  }

  protected cb func OnHoverOut(e: ref<inkPointerEvent>) -> Bool {
    if IsDefined(this.panel) {
      this.panel.OnButtonHover(this.row, this.col, false);
    }
    return false;
  }
}

public class YandexWavePanelPollCallback extends DelayCallback {
  public let panel: wref<YandexWaveRadioPanel>;
  public let generation: Int32;

  public func Call() -> Void {
    if IsDefined(this.panel) {
      this.panel.OnPollTick(this.generation);
    }
  }
}

public class YandexWaveBorder extends IScriptable {
  private let m_top: wref<inkRectangle>;
  private let m_bottom: wref<inkRectangle>;
  private let m_left: wref<inkRectangle>;
  private let m_right: wref<inkRectangle>;
  private let m_width: Float;
  private let m_height: Float;

  public func Build(parent: ref<inkCanvas>, width: Float, height: Float, thickness: Float, color: HDRColor) -> Void {
    this.m_width = width;
    this.m_height = height;
    this.m_top = this.MakeEdge(parent, n"bTop", inkEAnchor.TopLeft, 0.0, 0.0);
    this.m_bottom = this.MakeEdge(parent, n"bBottom", inkEAnchor.BottomLeft, 0.0, 1.0);
    this.m_left = this.MakeEdge(parent, n"bLeft", inkEAnchor.TopLeft, 0.0, 0.0);
    this.m_right = this.MakeEdge(parent, n"bRight", inkEAnchor.TopRight, 1.0, 0.0);
    this.SetThickness(thickness);
    this.SetColor(color);
  }

  public func SetThickness(thickness: Float) -> Void {
    if IsDefined(this.m_top) { this.m_top.SetSize(new Vector2(this.m_width, thickness)); }
    if IsDefined(this.m_bottom) { this.m_bottom.SetSize(new Vector2(this.m_width, thickness)); }
    if IsDefined(this.m_left) { this.m_left.SetSize(new Vector2(thickness, this.m_height)); }
    if IsDefined(this.m_right) { this.m_right.SetSize(new Vector2(thickness, this.m_height)); }
  }

  public func SetColor(color: HDRColor) -> Void {
    if IsDefined(this.m_top) { this.m_top.SetTintColor(color); }
    if IsDefined(this.m_bottom) { this.m_bottom.SetTintColor(color); }
    if IsDefined(this.m_left) { this.m_left.SetTintColor(color); }
    if IsDefined(this.m_right) { this.m_right.SetTintColor(color); }
  }

  private func MakeEdge(parent: ref<inkCanvas>, name: CName, anchor: inkEAnchor, ax: Float, ay: Float) -> ref<inkRectangle> {
    let edge: ref<inkRectangle> = new inkRectangle();
    edge.SetName(name);
    edge.SetAnchor(anchor);
    edge.SetAnchorPoint(new Vector2(ax, ay));
    edge.Reparent(parent);
    return edge;
  }
}

public class YandexWavePanelButton extends IScriptable {
  public let root: wref<inkCanvas>;
  public let bg: wref<inkRectangle>;
  public let border: ref<YandexWaveBorder>;
  public let label: wref<inkText>;
  public let row: Int32;
  public let col: Int32;
  public let value: String;
}

public class YandexWaveRadioPanel extends IScriptable {
  private let m_owner: wref<VehicleRadioPopupGameController>;
  private let m_root: wref<inkCanvas>;
  private let m_statusText: wref<inkText>;
  private let m_trackTitle: wref<inkText>;
  private let m_trackArtist: wref<inkText>;
  private let m_infoText: wref<inkText>;
  private let m_buttons: array<ref<YandexWavePanelButton>>;
  private let m_clicks: array<ref<YandexWavePanelClick>>;

  private let m_visible: Bool;
  private let m_closed: Bool;
  private let m_hoverRow: Int32;
  private let m_hoverCol: Int32;

  private let m_hasRevision: Bool;
  private let m_lastRevision: Uint64;
  private let m_pollGen: Int32;
  private let m_pollDelayId: DelayID;
  private let m_hasPollDelay: Bool;
  private let m_proceedAt: Float;
  private let m_proceedHeld: Bool;

  public func Build(owner: ref<VehicleRadioPopupGameController>) -> Void {
    this.m_owner = owner;
    this.m_hoverRow = -1;
    this.m_hoverCol = -1;

    if !IsDefined(owner) {
      return;
    }
    let rootCompound: wref<inkCompoundWidget> = owner.GetRootCompoundWidget();
    if !IsDefined(rootCompound) {
      return;
    }
    let host: wref<inkCompoundWidget> = rootCompound.GetWidget(n"containerRoot") as inkCompoundWidget;
    if !IsDefined(host) {
      return;
    }

    // Sized to match the full Radioport window height (1380px) and placed cleanly to the right
    // of the Radioport scrollbar (left edge +660, right edge +1820, aligned with Radioport header/bottom).
    let panelW: Float = 1160.0;
    let panelH: Float = 1380.0;
    let contentW: Float = 1072.0; // 1160 - 44*2 padding

    let root: ref<inkCanvas> = new inkCanvas();
    root.SetName(n"yandexWavePanel");
    root.SetAnchor(inkEAnchor.Centered);
    root.SetAnchorPoint(new Vector2(0.5, 0.5));
    root.SetTranslation(new Vector2(1240.0, -80.0));
    root.SetSize(new Vector2(panelW, panelH));
    root.SetVisible(false);
    root.Reparent(host, -1);
    this.m_root = root;

    let bg: ref<inkRectangle> = new inkRectangle();
    bg.SetName(n"ywBg");
    bg.SetAnchor(inkEAnchor.Fill);
    bg.SetTintColor(new HDRColor(0.04, 0.05, 0.075, 0.95));
    bg.Reparent(root);

    let topAccent: ref<inkRectangle> = new inkRectangle();
    topAccent.SetName(n"ywTopAccent");
    topAccent.SetAnchor(inkEAnchor.TopFillHorizontaly);
    topAccent.SetSize(new Vector2(panelW, 7.0));
    topAccent.SetTintColor(new HDRColor(0.95, 0.24, 0.29, 0.98));
    topAccent.Reparent(root);

    let outerBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    outerBorder.Build(root, panelW, panelH, 3.0, new HDRColor(0.37, 0.96, 1.0, 0.58));

    let layout: ref<inkVerticalPanel> = new inkVerticalPanel();
    layout.SetName(n"ywLayout");
    layout.SetAnchor(inkEAnchor.Fill);
    layout.SetMargin(new inkMargin(44.0, 42.0, 44.0, 40.0));
    layout.Reparent(root);

    // Header row
    let header: ref<inkCanvas> = new inkCanvas();
    header.SetName(n"ywHeader");
    header.SetSize(new Vector2(contentW, 64.0));
    header.Reparent(layout);

    let title: ref<inkText> = this.MakeText(n"ywTitle", "МОЯ ВОЛНА", 50, n"Semi-Bold", new HDRColor(0.95, 0.24, 0.29, 1.0));
    title.SetAnchor(inkEAnchor.CenterLeft);
    title.SetAnchorPoint(new Vector2(0.0, 0.5));
    title.SetHorizontalAlignment(textHorizontalAlignment.Left);
    title.SetVerticalAlignment(textVerticalAlignment.Center);
    title.SetSize(new Vector2(580.0, 64.0));
    title.Reparent(header);

    let statusText: ref<inkText> = this.MakeText(n"ywStatus", "ЗАГРУЗКА...", 32, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.94));
    statusText.SetAnchor(inkEAnchor.CenterRight);
    statusText.SetAnchorPoint(new Vector2(1.0, 0.5));
    statusText.SetHorizontalAlignment(textHorizontalAlignment.Right);
    statusText.SetVerticalAlignment(textVerticalAlignment.Center);
    statusText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    statusText.SetSize(new Vector2(460.0, 64.0));
    statusText.Reparent(header);
    this.m_statusText = statusText;

    this.AddDivider(layout, 16.0, 24.0, new HDRColor(0.37, 0.96, 1.0, 0.45), contentW);

    // Now Playing card (explicit inkCanvas coordinates so title and artist never overlap)
    let nowCard: ref<inkCanvas> = new inkCanvas();
    nowCard.SetName(n"ywNowCard");
    nowCard.SetSize(new Vector2(contentW, 300.0));
    nowCard.Reparent(layout);

    let nowBg: ref<inkRectangle> = new inkRectangle();
    nowBg.SetName(n"ywNowBg");
    nowBg.SetAnchor(inkEAnchor.Fill);
    nowBg.SetTintColor(new HDRColor(0.075, 0.095, 0.14, 0.90));
    nowBg.Reparent(nowCard);

    let nowBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    nowBorder.Build(nowCard, contentW, 300.0, 2.0, new HDRColor(0.37, 0.96, 1.0, 0.34));

    let nowCap: ref<inkText> = this.MakeText(n"ywNowCap", "СЕЙЧАС ИГРАЕТ", 24, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.84));
    nowCap.SetAnchor(inkEAnchor.TopLeft);
    nowCap.SetAnchorPoint(new Vector2(0.0, 0.0));
    nowCap.SetMargin(new inkMargin(30.0, 24.0, 30.0, 0.0));
    nowCap.SetSize(new Vector2(contentW - 60.0, 30.0));
    nowCap.SetHorizontalAlignment(textHorizontalAlignment.Left);
    nowCap.Reparent(nowCard);

    let trackTitle: ref<inkText> = this.MakeText(n"ywTrackTitle", "Моя волна", 50, n"Semi-Bold", new HDRColor(0.97, 0.98, 1.0, 1.0));
    trackTitle.SetAnchor(inkEAnchor.TopLeft);
    trackTitle.SetAnchorPoint(new Vector2(0.0, 0.0));
    trackTitle.SetMargin(new inkMargin(30.0, 72.0, 30.0, 0.0));
    trackTitle.SetSize(new Vector2(contentW - 60.0, 128.0));
    trackTitle.SetFitToContent(false);
    trackTitle.SetHorizontalAlignment(textHorizontalAlignment.Left);
    trackTitle.SetVerticalAlignment(textVerticalAlignment.Top);
    trackTitle.SetWrapping(true, contentW - 60.0, textWrappingPolicy.Default);
    trackTitle.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    trackTitle.Reparent(nowCard);
    this.m_trackTitle = trackTitle;

    let trackArtist: ref<inkText> = this.MakeText(n"ywTrackArtist", "", 36, n"Regular", new HDRColor(0.76, 0.83, 0.92, 1.0));
    trackArtist.SetAnchor(inkEAnchor.TopLeft);
    trackArtist.SetAnchorPoint(new Vector2(0.0, 0.0));
    trackArtist.SetMargin(new inkMargin(30.0, 214.0, 30.0, 0.0));
    trackArtist.SetSize(new Vector2(contentW - 60.0, 58.0));
    trackArtist.SetFitToContent(false);
    trackArtist.SetHorizontalAlignment(textHorizontalAlignment.Left);
    trackArtist.SetVerticalAlignment(textVerticalAlignment.Center);
    trackArtist.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    trackArtist.Reparent(nowCard);
    this.m_trackArtist = trackArtist;

    let infoText: ref<inkText> = this.MakeText(n"ywInfo", "", 26, n"Regular", new HDRColor(0.64, 0.74, 0.84, 0.95));
    infoText.SetSize(new Vector2(contentW, 40.0));
    infoText.SetFitToContent(false);
    infoText.SetMargin(new inkMargin(0.0, 18.0, 0.0, 0.0));
    infoText.SetHorizontalAlignment(textHorizontalAlignment.Left);
    infoText.SetVerticalAlignment(textVerticalAlignment.Center);
    infoText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    infoText.Reparent(layout);
    this.m_infoText = infoText;

    // Row 0: Primary actions + Combat/Everywhere toggle (1072 = 256 + 16 + 256 + 16 + 256 + 16 + 256)
    let row0: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow0", 18.0);
    this.AddButton(row0, 0, 0, "ЛАЙК", "like", 256.0, 110.0, 30, 0.0);
    this.AddButton(row0, 0, 1, "ДИЗЛАЙК", "dislike", 256.0, 110.0, 30, 16.0);
    this.AddButton(row0, 0, 2, "СКИП >>", "skip", 256.0, 110.0, 30, 16.0);
    this.AddButton(row0, 0, 3, "В БОЮ: ВЫКЛ", "combat", 256.0, 110.0, 28, 16.0);

    this.AddDivider(layout, 28.0, 24.0, new HDRColor(1.0, 1.0, 1.0, 0.16), contentW);

    // Row 1: Настроение (1072 = 152 + 14 + 204 + 14 + 216 + 14 + 236 + 14 + 208)
    this.AddSectionLabel(layout, "НАСТРОЕНИЕ", 16.0, contentW);
    let row1: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow1", 18.0);
    this.AddButton(row1, 1, 0, "Всё", "all", 152.0, 102.0, 30, 0.0);
    this.AddButton(row1, 1, 1, "Бодрое", "active", 204.0, 102.0, 30, 14.0);
    this.AddButton(row1, 1, 2, "Весёлое", "fun", 216.0, 102.0, 30, 14.0);
    this.AddButton(row1, 1, 3, "Спокойное", "calm", 236.0, 102.0, 30, 14.0);
    this.AddButton(row1, 1, 4, "Грустное", "sad", 208.0, 102.0, 30, 14.0);

    // Row 2: Характер (1072 = 254 + 16 + 256 + 16 + 266 + 16 + 248)
    this.AddSectionLabel(layout, "ХАРАКТЕР", 38.0, contentW);
    let row2: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow2", 18.0);
    this.AddButton(row2, 2, 0, "Обычный", "default", 254.0, 102.0, 30, 0.0);
    this.AddButton(row2, 2, 1, "Любимое", "favorite", 256.0, 102.0, 30, 16.0);
    this.AddButton(row2, 2, 2, "Популярное", "popular", 266.0, 102.0, 30, 16.0);
    this.AddButton(row2, 2, 3, "Незнакомое", "discover", 248.0, 102.0, 30, 16.0);

    // Row 3: Язык (1072 = 344 + 18 + 344 + 18 + 348)
    this.AddSectionLabel(layout, "ЯЗЫК", 38.0, contentW);
    let row3: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow3", 18.0);
    this.AddButton(row3, 3, 0, "Любой", "any", 344.0, 102.0, 30, 0.0);
    this.AddButton(row3, 3, 1, "Русский", "russian", 344.0, 102.0, 30, 18.0);
    this.AddButton(row3, 3, 2, "Иностранный", "not-russian", 348.0, 102.0, 30, 18.0);

    let footer: ref<inkText> = this.MakeText(n"ywFooter", "Хоткеи:  F6 Лайк  |  F7 Дизлайк  |  F8 Скип  |  F9 В бою", 24, n"Regular", new HDRColor(0.55, 0.64, 0.74, 0.85));
    footer.SetSize(new Vector2(contentW, 34.0));
    footer.SetFitToContent(false);
    footer.SetMargin(new inkMargin(0.0, 44.0, 0.0, 0.0));
    footer.SetHorizontalAlignment(textHorizontalAlignment.Left);
    footer.SetVerticalAlignment(textVerticalAlignment.Center);
    footer.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    footer.Reparent(layout);

    this.Refresh(true);
    this.UpdateVisuals();
  }

  public func IsShown() -> Bool {
    return this.m_visible && IsDefined(this.m_root) && this.m_root.IsVisible();
  }

  public func SetPanelVisible(show: Bool) -> Void {
    if this.m_closed {
      show = false;
    }
    if Equals(show, this.m_visible) {
      if show && !this.m_hasPollDelay {
        this.StartPolling();
      }
      return;
    }

    this.m_visible = show;
    if IsDefined(this.m_root) {
      this.m_root.SetVisible(show);
    }

    if show {
      this.Refresh(true);
      this.UpdateVisuals();
      this.StartPolling();
    } else {
      this.m_hoverRow = -1;
      this.m_hoverCol = -1;
      this.StopPolling();
    }
  }

  public func Shutdown() -> Void {
    this.m_closed = true;
    this.m_visible = false;
    this.m_proceedHeld = false;
    this.StopPolling();
    for btn in this.m_buttons {
      if IsDefined(btn.root) {
        btn.root.SetInteractive(false);
      }
    }
    if IsDefined(this.m_root) {
      this.m_root.SetVisible(false);
    }
    this.m_owner = null;
  }

  public func OnPollTick(generation: Int32) -> Void {
    if generation != this.m_pollGen || this.m_closed {
      return;
    }
    this.m_hasPollDelay = false;

    if !IsDefined(this.m_owner) || this.m_owner.RadioXLTabShown() != 0 {
      this.SetPanelVisible(false);
      return;
    }
    if !this.m_visible {
      return;
    }

    this.Refresh(false);
    this.ArmPoll();
  }

  public func OnButtonClick(row: Int32, col: Int32) -> Void {
    if this.m_closed || !this.m_visible {
      return;
    }
    let elapsed: Float = this.Now() - this.m_proceedAt;
    if (this.m_proceedHeld && elapsed < 2.0) || elapsed < 0.25 {
      return;
    }
    this.ActivateCell(row, col);
  }

  public func OnButtonHover(row: Int32, col: Int32, over: Bool) -> Void {
    if this.m_closed || !this.m_visible {
      return;
    }
    if over {
      this.m_hoverRow = row;
      this.m_hoverCol = col;
    } else if this.m_hoverRow == row && this.m_hoverCol == col {
      this.m_hoverRow = -1;
      this.m_hoverCol = -1;
    }
    this.UpdateVisuals();
  }

  public func TrackProceed(action: ListenerAction) -> Void {
    if Equals(ListenerAction.GetName(action), n"proceed") {
      let type: gameinputActionType = ListenerAction.GetType(action);
      this.m_proceedAt = this.Now();
      if Equals(type, gameinputActionType.BUTTON_PRESSED) {
        this.m_proceedHeld = true;
      } else if Equals(type, gameinputActionType.BUTTON_RELEASED) {
        this.m_proceedHeld = false;
      }
    }
  }

  private func ActivateCell(row: Int32, col: Int32) -> Void {
    let btn: ref<YandexWavePanelButton> = this.FindButton(row, col);
    if !IsDefined(btn) {
      return;
    }

    if IsDefined(this.m_owner) {
      this.m_owner.PlaySound(n"Button", n"OnPress");
    }

    if row == 0 {
      if col == 0 {
        YandexWaveBridge.ToggleLike();
      } else if col == 1 {
        YandexWaveBridge.Dislike();
      } else if col == 2 {
        YandexWaveBridge.Skip();
      } else if col == 3 {
        let sync = YandexWaveRadioSync.Get();
        if IsDefined(sync) {
          sync.ToggleCombatRadioMode();
        }
      }
    } else {
      let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
      let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
      let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");

      if row == 1 {
        mood = btn.value;
      } else if row == 2 {
        diversity = btn.value;
      } else if row == 3 {
        language = btn.value;
      }
      YandexWaveBridge.SetWaveSettings(mood, diversity, language);
    }

    this.Refresh(true);
    this.UpdateVisuals();
  }

  public func Refresh(force: Bool) -> Void {
    let rev: Uint64 = YandexWaveBridge.GetStateRevision();
    if !force && this.m_hasRevision && rev == this.m_lastRevision {
      return;
    }
    this.m_hasRevision = true;
    this.m_lastRevision = rev;

    let status: Int32 = YandexWaveBridge.GetStatusCode();
    let errMsg: String = YandexWaveBridge.GetErrorMessage();
    let title: String = YandexWaveBridge.GetTrackTitle();
    let artist: String = YandexWaveBridge.GetTrackArtist();
    let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
    let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
    let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");

    if IsDefined(this.m_statusText) {
      this.m_statusText.SetText(this.ShortStatusLabel(status));
      this.m_statusText.SetTintColor(this.StatusColor(status));
    }

    let hasTrack: Bool = StrLen(title) > 0 || StrLen(artist) > 0;
    if IsDefined(this.m_trackTitle) {
      if hasTrack {
        this.m_trackTitle.SetText(this.NonEmpty(title, "Моя волна"));
      } else {
        this.m_trackTitle.SetText(YandexWaveLabels.StatusLabel(status));
      }
    }

    if IsDefined(this.m_trackArtist) {
      if hasTrack {
        this.m_trackArtist.SetText(this.NonEmpty(artist, "Яндекс Музыка"));
      } else {
        this.m_trackArtist.SetText(StrLen(errMsg) > 0 ? errMsg : "Яндекс Музыка");
      }
    }

    if IsDefined(this.m_infoText) {
      if (status == 2 || status == 3 || status == 4) && StrLen(errMsg) > 0 {
        this.m_infoText.SetText(errMsg);
        this.m_infoText.SetTintColor(new HDRColor(0.95, 0.36, 0.36, 0.95));
      } else {
        let sync = YandexWaveRadioSync.Get();
        let combatTag: String = (IsDefined(sync) && sync.IsCombatRadioMode()) ? "  |  В БОЮ: ВКЛ (ВСЕ БЛОКИ СНЯТЫ)" : "";
        this.m_infoText.SetText(
          YandexWaveLabels.MoodLabel(mood)
          + "  |  "
          + YandexWaveLabels.DiversityLabel(diversity)
          + "  |  "
          + YandexWaveLabels.LanguageLabel(language)
          + combatTag
        );
        this.m_infoText.SetTintColor(new HDRColor(0.64, 0.74, 0.84, 0.95));
      }
    }

    this.UpdateVisuals();
  }

  private func UpdateVisuals() -> Void {
    let liked: Bool = YandexWaveBridge.IsLiked();
    let disliked: Bool = YandexWaveBridge.IsDisliked();
    let sync = YandexWaveRadioSync.Get();
    let combatMode: Bool = IsDefined(sync) && sync.IsCombatRadioMode();
    let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
    let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
    let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");

    for btn in this.m_buttons {
      let active: Bool = false;
      if btn.row == 0 {
        if btn.col == 0 {
          active = liked;
          if IsDefined(btn.label) { btn.label.SetText(liked ? "В ЛЮБИМОМ" : "ЛАЙК"); }
        } else if btn.col == 1 {
          active = disliked;
        } else if btn.col == 3 {
          active = combatMode;
          if IsDefined(btn.label) { btn.label.SetText(combatMode ? "В БОЮ: ВКЛ" : "В БОЮ: ВЫКЛ"); }
        }
      } else if btn.row == 1 {
        active = Equals(btn.value, mood);
      } else if btn.row == 2 {
        active = Equals(btn.value, diversity);
      } else if btn.row == 3 {
        active = Equals(btn.value, language);
      }

      let hovered: Bool = this.m_hoverRow == btn.row && this.m_hoverCol == btn.col;

      if IsDefined(btn.bg) {
        if active && btn.row == 0 && btn.col == 0 {
          btn.bg.SetTintColor(new HDRColor(0.32, 0.24, 0.08, 0.95));
        } else if active && btn.row == 0 && btn.col == 1 {
          btn.bg.SetTintColor(new HDRColor(0.36, 0.10, 0.12, 0.95));
        } else if active {
          btn.bg.SetTintColor(new HDRColor(0.10, 0.30, 0.36, 0.95));
        } else if hovered {
          btn.bg.SetTintColor(new HDRColor(0.18, 0.24, 0.34, 0.95));
        } else {
          btn.bg.SetTintColor(new HDRColor(0.085, 0.105, 0.155, 0.90));
        }
      }

      if IsDefined(btn.border) {
        if hovered {
          btn.border.SetColor(new HDRColor(0.95, 0.97, 1.0, 0.96));
          btn.border.SetThickness(3.0);
        } else if active && btn.row == 0 && btn.col == 0 {
          btn.border.SetColor(new HDRColor(1.0, 0.85, 0.25, 0.96));
          btn.border.SetThickness(3.0);
        } else if active && btn.row == 0 && btn.col == 1 {
          btn.border.SetColor(new HDRColor(0.95, 0.28, 0.32, 0.96));
          btn.border.SetThickness(3.0);
        } else if active {
          btn.border.SetColor(new HDRColor(0.37, 0.96, 1.0, 0.96));
          btn.border.SetThickness(3.0);
        } else {
          btn.border.SetColor(new HDRColor(0.24, 0.32, 0.44, 0.75));
          btn.border.SetThickness(1.8);
        }
      }

      if IsDefined(btn.label) {
        if active && btn.row == 0 && btn.col == 0 {
          btn.label.SetTintColor(new HDRColor(1.0, 0.88, 0.32, 1.0));
        } else if active && btn.row == 0 && btn.col == 1 {
          btn.label.SetTintColor(new HDRColor(1.0, 0.48, 0.50, 1.0));
        } else if active {
          btn.label.SetTintColor(new HDRColor(0.45, 0.98, 1.0, 1.0));
        } else if hovered {
          btn.label.SetTintColor(new HDRColor(1.0, 1.0, 1.0, 1.0));
        } else {
          btn.label.SetTintColor(new HDRColor(0.86, 0.90, 0.96, 0.96));
        }
      }
    }
  }

  private func MakeText(name: CName, text: String, fontSize: Int32, style: CName, color: HDRColor) -> ref<inkText> {
    let w: ref<inkText> = new inkText();
    w.SetName(name);
    w.SetText(text);
    w.SetFontFamily("base\\gameplay\\gui\\fonts\\raj\\raj.inkfontfamily", style);
    w.SetFontSize(fontSize);
    w.SetTintColor(color);
    return w;
  }

  private func AddDivider(parent: ref<inkVerticalPanel>, top: Float, bottom: Float, color: HDRColor, width: Float) -> Void {
    let line: ref<inkRectangle> = new inkRectangle();
    line.SetSize(new Vector2(width, 2.0));
    line.SetMargin(new inkMargin(0.0, top, 0.0, bottom));
    line.SetTintColor(color);
    line.Reparent(parent);
  }

  private func AddSectionLabel(parent: ref<inkVerticalPanel>, text: String, topMargin: Float, width: Float) -> Void {
    let lbl: ref<inkText> = this.MakeText(n"ywSec", text, 28, n"Semi-Bold", new HDRColor(0.45, 0.86, 0.96, 0.88));
    lbl.SetSize(new Vector2(width, 34.0));
    lbl.SetFitToContent(false);
    lbl.SetMargin(new inkMargin(0.0, topMargin, 0.0, 0.0));
    lbl.SetHorizontalAlignment(textHorizontalAlignment.Left);
    lbl.Reparent(parent);
  }

  private func MakeRow(parent: ref<inkVerticalPanel>, name: CName, topMargin: Float) -> ref<inkHorizontalPanel> {
    let row: ref<inkHorizontalPanel> = new inkHorizontalPanel();
    row.SetName(name);
    row.SetMargin(new inkMargin(0.0, topMargin, 0.0, 0.0));
    row.Reparent(parent);
    return row;
  }

  private func AddButton(parent: ref<inkHorizontalPanel>, row: Int32, col: Int32, text: String, value: String, width: Float, height: Float, fontSize: Int32, leftMargin: Float) -> Void {
    let box: ref<inkCanvas> = new inkCanvas();
    box.SetName(StringToName(s"ywBtn_\(row)_\(col)"));
    box.SetSize(new Vector2(width, height));
    if leftMargin > 0.0 {
      box.SetMargin(new inkMargin(leftMargin, 0.0, 0.0, 0.0));
    }
    box.SetInteractive(true);
    box.Reparent(parent);

    let bg: ref<inkRectangle> = new inkRectangle();
    bg.SetName(n"bg");
    bg.SetAnchor(inkEAnchor.Fill);
    bg.Reparent(box);

    let border: ref<YandexWaveBorder> = new YandexWaveBorder();
    border.Build(box, width, height, 1.8, new HDRColor(0.24, 0.32, 0.44, 0.75));

    let label: ref<inkText> = this.MakeText(n"label", text, fontSize, n"Medium", new HDRColor(0.86, 0.90, 0.96, 0.96));
    label.SetAnchor(inkEAnchor.Fill);
    label.SetMargin(new inkMargin(12.0, 0.0, 12.0, 0.0));
    label.SetHorizontalAlignment(textHorizontalAlignment.Center);
    label.SetVerticalAlignment(textVerticalAlignment.Center);
    label.SetContentHAlign(inkEHorizontalAlign.Center);
    label.SetContentVAlign(inkEVerticalAlign.Center);
    label.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    label.Reparent(box);

    let btn: ref<YandexWavePanelButton> = new YandexWavePanelButton();
    btn.root = box;
    btn.bg = bg;
    btn.border = border;
    btn.label = label;
    btn.row = row;
    btn.col = col;
    btn.value = value;
    ArrayPush(this.m_buttons, btn);

    let click: ref<YandexWavePanelClick> = new YandexWavePanelClick();
    click.panel = this;
    click.row = row;
    click.col = col;
    ArrayPush(this.m_clicks, click);

    box.RegisterToCallback(n"OnRelease", click, n"OnRelease");
    box.RegisterToCallback(n"OnHoverOver", click, n"OnHoverOver");
    box.RegisterToCallback(n"OnHoverOut", click, n"OnHoverOut");
  }

  private func FindButton(row: Int32, col: Int32) -> ref<YandexWavePanelButton> {
    for btn in this.m_buttons {
      if btn.row == row && btn.col == col {
        return btn;
      }
    }
    return null;
  }

  private func ShortStatusLabel(code: Int32) -> String {
    switch code {
      case 0: return "В ЭФИРЕ";
      case 1: return "ЗАГРУЗКА...";
      case 2: return "НУЖЕН ТОКЕН";
      case 3: return "ОШИБКА AUTH";
      case 4: return "НЕТ СВЯЗИ";
      case 5: return "ПАУЗА";
    }
    return "ЗАГРУЗКА...";
  }

  private func StatusColor(code: Int32) -> HDRColor {
    switch code {
      case 0: return new HDRColor(0.37, 0.96, 1.0, 0.96);
      case 1: return new HDRColor(1.0, 0.85, 0.25, 0.96);
      case 2:
      case 3:
      case 4: return new HDRColor(0.95, 0.30, 0.32, 0.98);
      case 5: return new HDRColor(0.68, 0.74, 0.82, 0.92);
    }
    return new HDRColor(0.37, 0.96, 1.0, 0.96);
  }

  private func NonEmpty(val: String, fallback: String) -> String {
    return StrLen(val) > 0 ? val : fallback;
  }

  private func StartPolling() -> Void {
    this.StopPolling();
    if this.m_closed || !this.m_visible {
      return;
    }
    this.ArmPoll();
  }

  private func StopPolling() -> Void {
    this.m_pollGen += 1;
    if this.m_hasPollDelay {
      this.m_hasPollDelay = false;
      let delay: ref<DelaySystem> = GameInstance.GetDelaySystem(this.SafeGameInstance());
      if IsDefined(delay) {
        delay.CancelCallback(this.m_pollDelayId);
      }
    }
  }

  private func ArmPoll() -> Void {
    let delay: ref<DelaySystem> = GameInstance.GetDelaySystem(this.SafeGameInstance());
    if !IsDefined(delay) {
      return;
    }
    let cb: ref<YandexWavePanelPollCallback> = new YandexWavePanelPollCallback();
    cb.panel = this;
    cb.generation = this.m_pollGen;
    this.m_pollDelayId = delay.DelayCallback(cb, 0.3, false);
    this.m_hasPollDelay = true;
  }

  private func SafeGameInstance() -> GameInstance {
    if IsDefined(this.m_owner) {
      let player: ref<GameObject> = this.m_owner.GetPlayerControlledObject();
      if IsDefined(player) {
        return player.GetGame();
      }
    }
    return GetGameInstance();
  }

  private func Now() -> Float {
    return EngineTime.ToFloat(GameInstance.GetEngineTime(this.SafeGameInstance()));
  }
}

// --- Station list row identification & popup controller hooks -----------------------------------

@addMethod(RadioStationListItemController)
public func IsYandexWaveStation() -> Bool {
  if !IsDefined(this.m_stationData) || !IsDefined(this.m_stationData.m_record) {
    return false;
  }
  let targetId: TweakDBID = TDBID.Create("RadioStation.RadioXL_" + NameToString(YandexWaveLabels.StationCName()));
  if this.m_stationData.m_record.GetID() == targetId {
    return true;
  }
  let uiIndex: Int32 = this.m_stationData.m_record.Index();
  if uiIndex < 0 {
    return false;
  }
  let stationEnum: ERadioStationList = RadioStationDataProvider.GetRadioStationByUIIndex(uiIndex);
  return Equals(RadioStationDataProvider.GetStationName(stationEnum), YandexWaveLabels.StationCName());
}

@addField(VehicleRadioPopupGameController)
private let m_yandexWavePanel: ref<YandexWaveRadioPanel>;

@addField(VehicleRadioPopupGameController)
private let m_yandexWaveSelected: Bool;

@addMethod(VehicleRadioPopupGameController)
private func UpdateYandexWaveVisibility() -> Void {
  if !IsDefined(this.m_yandexWavePanel) {
    return;
  }
  let show: Bool = this.m_yandexWaveSelected && this.RadioXLTabShown() == 0;
  this.m_yandexWavePanel.SetPanelVisible(show);
}

@wrapMethod(VehicleRadioPopupGameController)
protected cb func OnPlayerAttach(playerPuppet: ref<GameObject>) -> Bool {
  let result: Bool = wrappedMethod(playerPuppet);
  let panel: ref<YandexWaveRadioPanel> = new YandexWaveRadioPanel();
  panel.Build(this);
  this.m_yandexWavePanel = panel;

  let selected: wref<inkVirtualCompoundItemController> = IsDefined(this.m_listController)
    ? this.m_listController.GetSelectedItem()
    : null;
  let row: wref<RadioStationListItemController> = selected as RadioStationListItemController;
  this.m_yandexWaveSelected = IsDefined(row) && row.IsYandexWaveStation();
  this.UpdateYandexWaveVisibility();
  return result;
}

@wrapMethod(VehicleRadioPopupGameController)
protected func Select(previous: ref<inkVirtualCompoundItemController>, next: ref<inkVirtualCompoundItemController>) -> Void {
  wrappedMethod(previous, next);
  if IsDefined(next) {
    let row: wref<RadioStationListItemController> = next as RadioStationListItemController;
    this.m_yandexWaveSelected = IsDefined(row) && row.IsYandexWaveStation();
    this.UpdateYandexWaveVisibility();
  }
}

@wrapMethod(VehicleRadioPopupGameController)
public func RadioXLShowTab(next: Int32, dir: Int32) -> Void {
  wrappedMethod(next, dir);
  this.UpdateYandexWaveVisibility();
}

@wrapMethod(VehicleRadioPopupGameController)
protected cb func OnAction(action: ListenerAction, consumer: ListenerActionConsumer) -> Bool {
  if IsDefined(this.m_yandexWavePanel) {
    if this.RadioXLTabShown() != 0 {
      if this.m_yandexWavePanel.IsShown() {
        this.m_yandexWavePanel.SetPanelVisible(false);
      }
    } else if this.m_yandexWavePanel.IsShown() {
      this.m_yandexWavePanel.TrackProceed(action);
    }
  }
  return wrappedMethod(action, consumer);
}

@wrapMethod(VehicleRadioPopupGameController)
protected func OnClose() -> Void {
  if IsDefined(this.m_yandexWavePanel) {
    this.m_yandexWavePanel.Shutdown();
  }
  wrappedMethod();
}
