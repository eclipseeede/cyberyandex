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

public class YandexWaveQueueRow extends IScriptable {
  public let root: wref<inkCanvas>;
  public let bg: wref<inkRectangle>;
  public let border: ref<YandexWaveBorder>;
  public let numText: wref<inkText>;
  public let titleText: wref<inkText>;
  public let artistText: wref<inkText>;
  public let durText: wref<inkText>;
  public let index: Int32;
}

public class YandexWaveRadioPanel extends IScriptable {
  private let m_owner: wref<VehicleRadioPopupGameController>;
  private let m_settingsRoot: wref<inkCanvas>;
  private let m_playerRoot: wref<inkCanvas>;
  private let m_libraryRoot: wref<inkCanvas>;

  // Right panel (Standard Player) widgets
  private let m_statusText: wref<inkText>;
  private let m_trackTitle: wref<inkText>;
  private let m_trackArtist: wref<inkText>;
  private let m_infoText: wref<inkText>;
  private let m_progressFill: wref<inkRectangle>;
  private let m_elapsedText: wref<inkText>;
  private let m_durationText: wref<inkText>;
  private let m_eqBars: array<wref<inkRectangle>>;
  private let m_animStep: Int32;

  // Left panel (Mod Settings + Token + Tutorial) widgets
  private let m_tokenBadge: wref<inkText>;
  private let m_tokenDetail: wref<inkText>;

  // Library tab (My Wave Upcoming Queue) widgets
  private let m_libCountText: wref<inkText>;
  private let m_libNowTitle: wref<inkText>;
  private let m_libNowArtist: wref<inkText>;
  private let m_libNowDur: wref<inkText>;
  private let m_libEmptyText: wref<inkText>;
  private let m_queueRows: array<ref<YandexWaveQueueRow>>;

  private let m_buttons: array<ref<YandexWavePanelButton>>;
  private let m_clicks: array<ref<YandexWavePanelClick>>;

  private let m_visible: Bool;
  private let m_libraryVisible: Bool;
  private let m_closed: Bool;
  private let m_hoverRow: Int32;
  private let m_hoverCol: Int32;
  private let m_playlistCursor: Int32;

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

    // Symmetrical dual panels flanking Radioport (1160x1380 each, aligned top/bottom with Radioport).
    // Left panel: X = -1820..-660 | Radioport: -563..+581 | Right panel: X = +660..+1820.
    let panelW: Float = 1160.0;
    let panelH: Float = 1380.0;
    let contentW: Float = 1072.0; // 1160 - 44*2 padding

    this.BuildLeftSettingsPanel(host, panelW, panelH, contentW);
    this.BuildRightPlayerPanel(host, panelW, panelH, contentW);
    this.BuildLibraryQueuePanel(host, panelW, panelH, contentW);

    this.Refresh(true);
    this.UpdateVisuals();
  }

  private func CreatePanelFrame(host: ref<inkCompoundWidget>, name: CName, offsetX: Float, offsetY: Float, panelW: Float, panelH: Float) -> ref<inkCanvas> {
    let root: ref<inkCanvas> = new inkCanvas();
    root.SetName(name);
    root.SetAnchor(inkEAnchor.Centered);
    root.SetAnchorPoint(new Vector2(0.5, 0.5));
    root.SetTranslation(new Vector2(offsetX, offsetY));
    root.SetSize(new Vector2(panelW, panelH));
    root.SetVisible(false);
    root.Reparent(host, -1);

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

    return root;
  }

  // --- LEFT PANEL: Mod Settings (My Wave + Token + Tutorial) ---
  private func BuildLeftSettingsPanel(host: ref<inkCompoundWidget>, panelW: Float, panelH: Float, contentW: Float) -> Void {
    let root: ref<inkCanvas> = this.CreatePanelFrame(host, n"yandexWaveSettingsPanel", -1240.0, -80.0, panelW, panelH);
    this.m_settingsRoot = root;

    let layout: ref<inkVerticalPanel> = new inkVerticalPanel();
    layout.SetName(n"ywSettingsLayout");
    layout.SetAnchor(inkEAnchor.Fill);
    layout.SetMargin(new inkMargin(44.0, 30.0, 44.0, 26.0));
    layout.Reparent(root);

    // Header
    let header: ref<inkCanvas> = new inkCanvas();
    header.SetName(n"ywSetHeader");
    header.SetSize(new Vector2(contentW, 54.0));
    header.Reparent(layout);

    let title: ref<inkText> = this.MakeText(n"ywSetTitle", "НАСТРОЙКИ МОДА", 44, n"Semi-Bold", new HDRColor(0.95, 0.24, 0.29, 1.0));
    title.SetAnchor(inkEAnchor.CenterLeft);
    title.SetAnchorPoint(new Vector2(0.0, 0.5));
    title.SetHorizontalAlignment(textHorizontalAlignment.Left);
    title.SetVerticalAlignment(textVerticalAlignment.Center);
    title.SetSize(new Vector2(620.0, 54.0));
    title.Reparent(header);

    let sub: ref<inkText> = this.MakeText(n"ywSetSub", "CYBERYANDEX", 28, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.90));
    sub.SetAnchor(inkEAnchor.CenterRight);
    sub.SetAnchorPoint(new Vector2(1.0, 0.5));
    sub.SetHorizontalAlignment(textHorizontalAlignment.Right);
    sub.SetVerticalAlignment(textVerticalAlignment.Center);
    sub.SetSize(new Vector2(420.0, 54.0));
    sub.Reparent(header);

    this.AddDivider(layout, 10.0, 12.0, new HDRColor(0.37, 0.96, 1.0, 0.45), contentW);

    // Row 8: Playback Source + Bitrate (1072 = 244 + 14 + 274 + 14 + 334 + 14 + 178)
    this.AddSectionLabel(layout, "ИСТОЧНИК И КАЧЕСТВО", 2.0, contentW);
    let row8: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow8", 8.0);
    this.AddButton(row8, 8, 0, "МОЯ ВОЛНА", "src_wave", 244.0, 68.0, 26, 0.0);
    this.AddButton(row8, 8, 1, "МНЕ НРАВИТСЯ", "src_likes", 274.0, 68.0, 26, 14.0);
    this.AddButton(row8, 8, 2, "ПЛЕЙЛИСТ >", "src_playlist", 334.0, 68.0, 24, 14.0);
    this.AddButton(row8, 8, 3, "192 KBPS", "bitrate", 178.0, 68.0, 25, 14.0);

    // Row 1: Настроение (1072 = 152 + 14 + 204 + 14 + 216 + 14 + 236 + 14 + 208)
    this.AddSectionLabel(layout, "НАСТРОЕНИЕ ВОЛНЫ", 14.0, contentW);
    let row1: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow1", 8.0);
    this.AddButton(row1, 1, 0, "Всё", "all", 152.0, 66.0, 26, 0.0);
    this.AddButton(row1, 1, 1, "Бодрое", "active", 204.0, 66.0, 26, 14.0);
    this.AddButton(row1, 1, 2, "Весёлое", "fun", 216.0, 66.0, 26, 14.0);
    this.AddButton(row1, 1, 3, "Спокойное", "calm", 236.0, 66.0, 26, 14.0);
    this.AddButton(row1, 1, 4, "Грустное", "sad", 208.0, 66.0, 26, 14.0);

    // Row 2: Характер (1072 = 254 + 16 + 256 + 16 + 266 + 16 + 248)
    this.AddSectionLabel(layout, "ХАРАКТЕР ПОДБОРКИ", 14.0, contentW);
    let row2: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow2", 8.0);
    this.AddButton(row2, 2, 0, "Обычный", "default", 254.0, 66.0, 26, 0.0);
    this.AddButton(row2, 2, 1, "Любимое", "favorite", 256.0, 66.0, 26, 16.0);
    this.AddButton(row2, 2, 2, "Популярное", "popular", 266.0, 66.0, 26, 16.0);
    this.AddButton(row2, 2, 3, "Незнакомое", "discover", 248.0, 66.0, 26, 16.0);

    // Row 3: Язык (1072 = 344 + 18 + 344 + 18 + 348)
    this.AddSectionLabel(layout, "ЯЗЫК ТРЕКОВ", 14.0, contentW);
    let row3: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow3", 8.0);
    this.AddButton(row3, 3, 0, "Любой", "any", 344.0, 66.0, 26, 0.0);
    this.AddButton(row3, 3, 1, "Русский", "russian", 344.0, 66.0, 26, 18.0);
    this.AddButton(row3, 3, 2, "Иностранный", "not-russian", 348.0, 66.0, 26, 18.0);

    this.AddDivider(layout, 18.0, 14.0, new HDRColor(1.0, 1.0, 1.0, 0.16), contentW);

    // Token management section
    this.AddSectionLabel(layout, "ТОКЕН ЯНДЕКС МУЗЫКИ", 2.0, contentW);

    let tokenCard: ref<inkCanvas> = new inkCanvas();
    tokenCard.SetName(n"ywTokenCard");
    tokenCard.SetSize(new Vector2(contentW, 108.0));
    tokenCard.SetMargin(new inkMargin(0.0, 8.0, 0.0, 0.0));
    tokenCard.Reparent(layout);

    let tokenBg: ref<inkRectangle> = new inkRectangle();
    tokenBg.SetName(n"ywTokenBg");
    tokenBg.SetAnchor(inkEAnchor.Fill);
    tokenBg.SetTintColor(new HDRColor(0.075, 0.095, 0.14, 0.90));
    tokenBg.Reparent(tokenCard);

    let tokenBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    tokenBorder.Build(tokenCard, contentW, 108.0, 2.0, new HDRColor(0.37, 0.96, 1.0, 0.34));

    let tokenCap: ref<inkText> = this.MakeText(n"ywTokenCap", "СТАТУС АВТОРИЗАЦИИ", 22, n"Medium", new HDRColor(0.64, 0.74, 0.84, 0.92));
    tokenCap.SetAnchor(inkEAnchor.TopLeft);
    tokenCap.SetAnchorPoint(new Vector2(0.0, 0.0));
    tokenCap.SetMargin(new inkMargin(24.0, 14.0, 0.0, 0.0));
    tokenCap.SetSize(new Vector2(540.0, 30.0));
    tokenCap.SetFitToContent(false);
    tokenCap.SetHorizontalAlignment(textHorizontalAlignment.Left);
    tokenCap.Reparent(tokenCard);

    let tokenBadge: ref<inkText> = this.MakeText(n"ywTokenBadge", "ПРОВЕРКА...", 24, n"Semi-Bold", new HDRColor(0.37, 0.96, 1.0, 0.96));
    tokenBadge.SetAnchor(inkEAnchor.TopRight);
    tokenBadge.SetAnchorPoint(new Vector2(1.0, 0.0));
    tokenBadge.SetMargin(new inkMargin(0.0, 14.0, 24.0, 0.0));
    tokenBadge.SetSize(new Vector2(460.0, 30.0));
    tokenBadge.SetFitToContent(false);
    tokenBadge.SetHorizontalAlignment(textHorizontalAlignment.Right);
    tokenBadge.Reparent(tokenCard);
    this.m_tokenBadge = tokenBadge;

    let tokenDetail: ref<inkText> = this.MakeText(n"ywTokenDetail", "", 25, n"Regular", new HDRColor(0.92, 0.95, 1.0, 0.96));
    tokenDetail.SetAnchor(inkEAnchor.TopLeft);
    tokenDetail.SetAnchorPoint(new Vector2(0.0, 0.0));
    tokenDetail.SetMargin(new inkMargin(24.0, 52.0, 24.0, 0.0));
    tokenDetail.SetSize(new Vector2(contentW - 48.0, 42.0));
    tokenDetail.SetFitToContent(false);
    tokenDetail.SetHorizontalAlignment(textHorizontalAlignment.Left);
    tokenDetail.SetVerticalAlignment(textVerticalAlignment.Center);
    tokenDetail.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    tokenDetail.Reparent(tokenCard);
    this.m_tokenDetail = tokenDetail;

    // Row 4: Token action buttons (1072 = 358 + 16 + 402 + 16 + 280)
    let row4: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow4", 12.0);
    this.AddButton(row4, 4, 0, "ОТКРЫТЬ В БРАУЗЕРЕ", "open_oauth", 358.0, 74.0, 25, 0.0);
    this.AddButton(row4, 4, 1, "ВСТАВИТЬ ИЗ БУФЕРА", "paste_token", 402.0, 74.0, 25, 16.0);
    this.AddButton(row4, 4, 2, "ПЕРЕПОДКЛЮЧИТЬ", "reconnect", 280.0, 74.0, 24, 16.0);

    this.AddDivider(layout, 18.0, 14.0, new HDRColor(1.0, 1.0, 1.0, 0.16), contentW);

    // Tutorial section
    this.AddSectionLabel(layout, "КАК ПОЛУЧИТЬ ТОКЕН (ТУТОРИАЛ)", 2.0, contentW);

    let tutCard: ref<inkCanvas> = new inkCanvas();
    tutCard.SetName(n"ywTutCard");
    tutCard.SetSize(new Vector2(contentW, 272.0));
    tutCard.SetMargin(new inkMargin(0.0, 10.0, 0.0, 0.0));
    tutCard.Reparent(layout);

    let tutBg: ref<inkRectangle> = new inkRectangle();
    tutBg.SetName(n"ywTutBg");
    tutBg.SetAnchor(inkEAnchor.Fill);
    tutBg.SetTintColor(new HDRColor(0.06, 0.08, 0.12, 0.88));
    tutBg.Reparent(tutCard);

    let tutBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    tutBorder.Build(tutCard, contentW, 272.0, 2.0, new HDRColor(0.24, 0.36, 0.48, 0.72));

    this.AddTutorialLine(tutCard, 14.0, "1. Нажми «ОТКРЫТЬ В БРАУЗЕРЕ» — откроется вход Яндекс ID.", new HDRColor(0.92, 0.95, 1.0, 0.96), contentW);
    this.AddTutorialLine(tutCard, 62.0, "2. Войди в свой аккаунт с Яндекс Плюс и разреши доступ.", new HDRColor(0.92, 0.95, 1.0, 0.96), contentW);
    this.AddTutorialLine(tutCard, 110.0, "3. Скопируй всю ссылку из адресной строки браузера (Ctrl+C).", new HDRColor(0.92, 0.95, 1.0, 0.96), contentW);
    this.AddTutorialLine(tutCard, 158.0, "4. Вернись в игру и нажми «ВСТАВИТЬ ИЗ БУФЕРА».", new HDRColor(0.45, 0.98, 1.0, 0.96), contentW);
    this.AddTutorialLine(tutCard, 212.0, "Вручную: red4ext\\plugins\\YandexWave\\config.json  (\"oauth_token\")", new HDRColor(0.58, 0.68, 0.78, 0.90), contentW);
  }

  private func AddTutorialLine(parent: ref<inkCanvas>, topOffset: Float, text: String, color: HDRColor, contentW: Float) -> Void {
    let line: ref<inkText> = this.MakeText(n"ywTutLine", text, 25, n"Regular", color);
    line.SetAnchor(inkEAnchor.TopLeft);
    line.SetAnchorPoint(new Vector2(0.0, 0.0));
    line.SetMargin(new inkMargin(26.0, topOffset, 26.0, 0.0));
    line.SetSize(new Vector2(contentW - 52.0, 48.0));
    line.SetFitToContent(false);
    line.SetHorizontalAlignment(textHorizontalAlignment.Left);
    line.SetVerticalAlignment(textVerticalAlignment.Center);
    line.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    line.Reparent(parent);
  }

  // --- RIGHT PANEL: Standard Media Player (No Like / No Dislike) ---
  private func BuildRightPlayerPanel(host: ref<inkCompoundWidget>, panelW: Float, panelH: Float, contentW: Float) -> Void {
    let root: ref<inkCanvas> = this.CreatePanelFrame(host, n"yandexWavePlayerPanel", 1240.0, -80.0, panelW, panelH);
    this.m_playerRoot = root;

    let layout: ref<inkVerticalPanel> = new inkVerticalPanel();
    layout.SetName(n"ywPlayerLayout");
    layout.SetAnchor(inkEAnchor.Fill);
    layout.SetMargin(new inkMargin(44.0, 36.0, 44.0, 32.0));
    layout.Reparent(root);

    // Header
    let header: ref<inkCanvas> = new inkCanvas();
    header.SetName(n"ywHeader");
    header.SetSize(new Vector2(contentW, 60.0));
    header.Reparent(layout);

    let title: ref<inkText> = this.MakeText(n"ywTitle", "МОЯ ВОЛНА", 48, n"Semi-Bold", new HDRColor(0.95, 0.24, 0.29, 1.0));
    title.SetAnchor(inkEAnchor.CenterLeft);
    title.SetAnchorPoint(new Vector2(0.0, 0.5));
    title.SetHorizontalAlignment(textHorizontalAlignment.Left);
    title.SetVerticalAlignment(textVerticalAlignment.Center);
    title.SetSize(new Vector2(560.0, 60.0));
    title.Reparent(header);

    let statusText: ref<inkText> = this.MakeText(n"ywStatus", "ЗАГРУЗКА...", 32, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.94));
    statusText.SetAnchor(inkEAnchor.CenterRight);
    statusText.SetAnchorPoint(new Vector2(1.0, 0.5));
    statusText.SetHorizontalAlignment(textHorizontalAlignment.Right);
    statusText.SetVerticalAlignment(textVerticalAlignment.Center);
    statusText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    statusText.SetSize(new Vector2(480.0, 60.0));
    statusText.Reparent(header);
    this.m_statusText = statusText;

    this.AddDivider(layout, 14.0, 22.0, new HDRColor(0.37, 0.96, 1.0, 0.45), contentW);

    // Standard Player Now Playing Stage
    let nowCard: ref<inkCanvas> = new inkCanvas();
    nowCard.SetName(n"ywNowCard");
    nowCard.SetSize(new Vector2(contentW, 520.0));
    nowCard.Reparent(layout);

    let nowBg: ref<inkRectangle> = new inkRectangle();
    nowBg.SetName(n"ywNowBg");
    nowBg.SetAnchor(inkEAnchor.Fill);
    nowBg.SetTintColor(new HDRColor(0.07, 0.09, 0.135, 0.92));
    nowBg.Reparent(nowCard);

    let nowBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    nowBorder.Build(nowCard, contentW, 520.0, 2.0, new HDRColor(0.37, 0.96, 1.0, 0.36));

    let nowCap: ref<inkText> = this.MakeText(n"ywNowCap", "СЕЙЧАС ИГРАЕТ  |  104.9 FM", 26, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.86));
    nowCap.SetAnchor(inkEAnchor.TopLeft);
    nowCap.SetAnchorPoint(new Vector2(0.0, 0.0));
    nowCap.SetMargin(new inkMargin(36.0, 28.0, 36.0, 0.0));
    nowCap.SetSize(new Vector2(contentW - 72.0, 34.0));
    nowCap.SetFitToContent(false);
    nowCap.SetHorizontalAlignment(textHorizontalAlignment.Center);
    nowCap.Reparent(nowCard);

    // Stylized 9-bar wave visualizer centered in upper stage
    let eqHost: ref<inkCanvas> = new inkCanvas();
    eqHost.SetName(n"ywEqHost");
    eqHost.SetAnchor(inkEAnchor.TopCenter);
    eqHost.SetAnchorPoint(new Vector2(0.5, 0.0));
    eqHost.SetMargin(new inkMargin(0.0, 82.0, 0.0, 0.0));
    eqHost.SetSize(new Vector2(360.0, 96.0));
    eqHost.Reparent(nowCard);

    let barIdx: Int32 = 0;
    while barIdx < 9 {
      let bar: ref<inkRectangle> = new inkRectangle();
      bar.SetName(StringToName(s"ywBar_\(barIdx)"));
      bar.SetAnchor(inkEAnchor.BottomLeft);
      bar.SetAnchorPoint(new Vector2(0.0, 1.0));
      bar.SetMargin(new inkMargin(Cast<Float>(barIdx) * 42.0, 0.0, 0.0, 0.0));
      bar.SetSize(new Vector2(24.0, 32.0));
      if barIdx == 4 {
        bar.SetTintColor(new HDRColor(0.95, 0.24, 0.29, 0.95));
      } else {
        bar.SetTintColor(new HDRColor(0.37, 0.96, 1.0, 0.85));
      }
      bar.Reparent(eqHost);
      ArrayPush(this.m_eqBars, bar);
      barIdx += 1;
    }

    let trackTitle: ref<inkText> = this.MakeText(n"ywTrackTitle", "Моя волна", 56, n"Semi-Bold", new HDRColor(0.98, 0.99, 1.0, 1.0));
    trackTitle.SetAnchor(inkEAnchor.TopLeft);
    trackTitle.SetAnchorPoint(new Vector2(0.0, 0.0));
    trackTitle.SetMargin(new inkMargin(36.0, 206.0, 36.0, 0.0));
    trackTitle.SetSize(new Vector2(contentW - 72.0, 138.0));
    trackTitle.SetFitToContent(false);
    trackTitle.SetHorizontalAlignment(textHorizontalAlignment.Center);
    trackTitle.SetVerticalAlignment(textVerticalAlignment.Center);
    trackTitle.SetWrapping(true, contentW - 72.0, textWrappingPolicy.Default);
    trackTitle.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    trackTitle.Reparent(nowCard);
    this.m_trackTitle = trackTitle;

    let trackArtist: ref<inkText> = this.MakeText(n"ywTrackArtist", "", 36, n"Regular", new HDRColor(0.76, 0.84, 0.94, 1.0));
    trackArtist.SetAnchor(inkEAnchor.TopLeft);
    trackArtist.SetAnchorPoint(new Vector2(0.0, 0.0));
    trackArtist.SetMargin(new inkMargin(36.0, 354.0, 36.0, 0.0));
    trackArtist.SetSize(new Vector2(contentW - 72.0, 56.0));
    trackArtist.SetFitToContent(false);
    trackArtist.SetHorizontalAlignment(textHorizontalAlignment.Center);
    trackArtist.SetVerticalAlignment(textVerticalAlignment.Center);
    trackArtist.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    trackArtist.Reparent(nowCard);
    this.m_trackArtist = trackArtist;

    let infoText: ref<inkText> = this.MakeText(n"ywInfo", "", 26, n"Regular", new HDRColor(0.58, 0.72, 0.84, 0.94));
    infoText.SetAnchor(inkEAnchor.TopLeft);
    infoText.SetAnchorPoint(new Vector2(0.0, 0.0));
    infoText.SetMargin(new inkMargin(36.0, 440.0, 36.0, 0.0));
    infoText.SetSize(new Vector2(contentW - 72.0, 44.0));
    infoText.SetFitToContent(false);
    infoText.SetHorizontalAlignment(textHorizontalAlignment.Center);
    infoText.SetVerticalAlignment(textVerticalAlignment.Center);
    infoText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    infoText.Reparent(nowCard);
    this.m_infoText = infoText;

    // Progress Bar Block
    let progBox: ref<inkCanvas> = new inkCanvas();
    progBox.SetName(n"ywProgressBox");
    progBox.SetSize(new Vector2(contentW, 88.0));
    progBox.SetMargin(new inkMargin(0.0, 28.0, 0.0, 0.0));
    progBox.Reparent(layout);

    let progBg: ref<inkRectangle> = new inkRectangle();
    progBg.SetName(n"ywProgBg");
    progBg.SetAnchor(inkEAnchor.TopLeft);
    progBg.SetAnchorPoint(new Vector2(0.0, 0.0));
    progBg.SetMargin(new inkMargin(0.0, 14.0, 0.0, 0.0));
    progBg.SetSize(new Vector2(contentW, 12.0));
    progBg.SetTintColor(new HDRColor(0.14, 0.19, 0.27, 0.95));
    progBg.Reparent(progBox);

    let progFill: ref<inkRectangle> = new inkRectangle();
    progFill.SetName(n"ywProgFill");
    progFill.SetAnchor(inkEAnchor.TopLeft);
    progFill.SetAnchorPoint(new Vector2(0.0, 0.0));
    progFill.SetMargin(new inkMargin(0.0, 14.0, 0.0, 0.0));
    progFill.SetSize(new Vector2(0.0, 12.0));
    progFill.SetTintColor(new HDRColor(0.37, 0.96, 1.0, 0.96));
    progFill.Reparent(progBox);
    this.m_progressFill = progFill;

    let elapsedText: ref<inkText> = this.MakeText(n"ywElapsed", "00:00", 26, n"Medium", new HDRColor(0.76, 0.84, 0.94, 0.94));
    elapsedText.SetAnchor(inkEAnchor.TopLeft);
    elapsedText.SetAnchorPoint(new Vector2(0.0, 0.0));
    elapsedText.SetMargin(new inkMargin(0.0, 42.0, 0.0, 0.0));
    elapsedText.SetSize(new Vector2(260.0, 34.0));
    elapsedText.SetFitToContent(false);
    elapsedText.SetHorizontalAlignment(textHorizontalAlignment.Left);
    elapsedText.Reparent(progBox);
    this.m_elapsedText = elapsedText;

    let durationText: ref<inkText> = this.MakeText(n"ywDuration", "LIVE", 26, n"Medium", new HDRColor(0.58, 0.68, 0.80, 0.90));
    durationText.SetAnchor(inkEAnchor.TopRight);
    durationText.SetAnchorPoint(new Vector2(1.0, 0.0));
    durationText.SetMargin(new inkMargin(0.0, 42.0, 0.0, 0.0));
    durationText.SetSize(new Vector2(260.0, 34.0));
    durationText.SetFitToContent(false);
    durationText.SetHorizontalAlignment(textHorizontalAlignment.Right);
    durationText.Reparent(progBox);
    this.m_durationText = durationText;

    // Row 0: Standard Transport Controls + Prev + Like (1072 = 152 + 14 + 236 + 14 + 236 + 14 + 206 + 14 + 186)
    let row0: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow0", 22.0);
    this.AddButton(row0, 0, 0, "<<", "prev", 152.0, 124.0, 34, 0.0);
    this.AddButton(row0, 0, 1, "ПАУЗА ||", "pause", 236.0, 124.0, 28, 14.0);
    this.AddButton(row0, 0, 2, "СЛЕДУЮЩИЙ >>", "skip", 236.0, 124.0, 26, 14.0);
    this.AddButton(row0, 0, 3, "ЛАЙК", "like", 206.0, 124.0, 28, 14.0);
    this.AddButton(row0, 0, 4, "ОБНОВИТЬ", "reconnect_player", 186.0, 124.0, 25, 14.0);

    this.AddDivider(layout, 30.0, 24.0, new HDRColor(1.0, 1.0, 1.0, 0.16), contentW);

    // Row 5: Combat / Everywhere Radio Mode
    this.AddSectionLabel(layout, "РЕЖИМ ВОСПРОИЗВЕДЕНИЯ", 4.0, contentW);
    let row5: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow5", 16.0);
    this.AddButton(row5, 5, 0, "РАДИО В БОЮ И НА ЗАДАНИЯХ: ВЫКЛ", "combat", contentW, 112.0, 32, 0.0);

    let modeDesc: ref<inkText> = this.MakeText(
      n"ywModeDesc",
      "Снимает блокировки радио на заданиях, в бою, диалогах и меню; отключает фоновую музыку.",
      24,
      n"Regular",
      new HDRColor(0.60, 0.70, 0.80, 0.90)
    );
    modeDesc.SetSize(new Vector2(contentW, 56.0));
    modeDesc.SetFitToContent(false);
    modeDesc.SetMargin(new inkMargin(0.0, 18.0, 0.0, 0.0));
    modeDesc.SetHorizontalAlignment(textHorizontalAlignment.Left);
    modeDesc.SetVerticalAlignment(textVerticalAlignment.Top);
    modeDesc.SetWrapping(true, contentW, textWrappingPolicy.Default);
    modeDesc.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    modeDesc.Reparent(layout);

    let footer: ref<inkText> = this.MakeText(n"ywFooter", "Хоткеи:  F6 Лайк  |  F7 Радио в бою  |  F8 Следующий трек", 24, n"Regular", new HDRColor(0.55, 0.64, 0.74, 0.85));
    footer.SetSize(new Vector2(contentW, 34.0));
    footer.SetFitToContent(false);
    footer.SetMargin(new inkMargin(0.0, 34.0, 0.0, 0.0));
    footer.SetHorizontalAlignment(textHorizontalAlignment.Left);
    footer.SetVerticalAlignment(textVerticalAlignment.Center);
    footer.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    footer.Reparent(layout);
  }

  // --- LIBRARY TAB PANEL: My Wave Upcoming Track Queue ---
  private func BuildLibraryQueuePanel(host: ref<inkCompoundWidget>, panelW: Float, panelH: Float, contentW: Float) -> Void {
    let root: ref<inkCanvas> = this.CreatePanelFrame(host, n"yandexWaveLibraryQueuePanel", 1240.0, -80.0, panelW, panelH);
    this.m_libraryRoot = root;

    let layout: ref<inkVerticalPanel> = new inkVerticalPanel();
    layout.SetName(n"ywLibLayout");
    layout.SetAnchor(inkEAnchor.Fill);
    layout.SetMargin(new inkMargin(44.0, 36.0, 44.0, 32.0));
    layout.Reparent(root);

    // Header
    let header: ref<inkCanvas> = new inkCanvas();
    header.SetName(n"ywLibHeader");
    header.SetSize(new Vector2(contentW, 58.0));
    header.Reparent(layout);

    let title: ref<inkText> = this.MakeText(n"ywLibTitle", "ОЧЕРЕДЬ: МОЯ ВОЛНА", 44, n"Semi-Bold", new HDRColor(0.95, 0.24, 0.29, 1.0));
    title.SetAnchor(inkEAnchor.CenterLeft);
    title.SetAnchorPoint(new Vector2(0.0, 0.5));
    title.SetHorizontalAlignment(textHorizontalAlignment.Left);
    title.SetVerticalAlignment(textVerticalAlignment.Center);
    title.SetSize(new Vector2(680.0, 58.0));
    title.Reparent(header);

    let countText: ref<inkText> = this.MakeText(n"ywLibCount", "В ОЧЕРЕДИ: 0", 28, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.94));
    countText.SetAnchor(inkEAnchor.CenterRight);
    countText.SetAnchorPoint(new Vector2(1.0, 0.5));
    countText.SetHorizontalAlignment(textHorizontalAlignment.Right);
    countText.SetVerticalAlignment(textVerticalAlignment.Center);
    countText.SetSize(new Vector2(360.0, 58.0));
    countText.Reparent(header);
    this.m_libCountText = countText;

    this.AddDivider(layout, 12.0, 16.0, new HDRColor(0.37, 0.96, 1.0, 0.45), contentW);

    // Currently Playing card
    this.AddSectionLabel(layout, "СЕЙЧАС ИГРАЕТ", 0.0, contentW);

    let nowBox: ref<inkCanvas> = new inkCanvas();
    nowBox.SetName(n"ywLibNow");
    nowBox.SetSize(new Vector2(contentW, 114.0));
    nowBox.SetMargin(new inkMargin(0.0, 10.0, 0.0, 0.0));
    nowBox.Reparent(layout);

    let nowBg: ref<inkRectangle> = new inkRectangle();
    nowBg.SetName(n"ywLibNowBg");
    nowBg.SetAnchor(inkEAnchor.Fill);
    nowBg.SetTintColor(new HDRColor(0.08, 0.18, 0.24, 0.92));
    nowBg.Reparent(nowBox);

    let nowBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    nowBorder.Build(nowBox, contentW, 114.0, 2.5, new HDRColor(0.37, 0.96, 1.0, 0.85));

    let nowTitle: ref<inkText> = this.MakeText(n"ywLibNowTitle", "Моя волна", 34, n"Semi-Bold", new HDRColor(0.98, 0.99, 1.0, 1.0));
    nowTitle.SetAnchor(inkEAnchor.TopLeft);
    nowTitle.SetAnchorPoint(new Vector2(0.0, 0.0));
    nowTitle.SetMargin(new inkMargin(26.0, 18.0, 150.0, 0.0));
    nowTitle.SetSize(new Vector2(contentW - 180.0, 42.0));
    nowTitle.SetFitToContent(false);
    nowTitle.SetHorizontalAlignment(textHorizontalAlignment.Left);
    nowTitle.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    nowTitle.Reparent(nowBox);
    this.m_libNowTitle = nowTitle;

    let nowArtist: ref<inkText> = this.MakeText(n"ywLibNowArtist", "", 26, n"Regular", new HDRColor(0.68, 0.86, 0.96, 0.96));
    nowArtist.SetAnchor(inkEAnchor.TopLeft);
    nowArtist.SetAnchorPoint(new Vector2(0.0, 0.0));
    nowArtist.SetMargin(new inkMargin(26.0, 64.0, 150.0, 0.0));
    nowArtist.SetSize(new Vector2(contentW - 180.0, 34.0));
    nowArtist.SetFitToContent(false);
    nowArtist.SetHorizontalAlignment(textHorizontalAlignment.Left);
    nowArtist.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    nowArtist.Reparent(nowBox);
    this.m_libNowArtist = nowArtist;

    let nowDur: ref<inkText> = this.MakeText(n"ywLibNowDur", "LIVE", 28, n"Medium", new HDRColor(0.45, 0.98, 1.0, 0.96));
    nowDur.SetAnchor(inkEAnchor.CenterRight);
    nowDur.SetAnchorPoint(new Vector2(1.0, 0.5));
    nowDur.SetMargin(new inkMargin(0.0, 0.0, 26.0, 0.0));
    nowDur.SetSize(new Vector2(130.0, 40.0));
    nowDur.SetFitToContent(false);
    nowDur.SetHorizontalAlignment(textHorizontalAlignment.Right);
    nowDur.Reparent(nowBox);
    this.m_libNowDur = nowDur;

    // Upcoming queue list (up to 8 clickable tracks)
    this.AddSectionLabel(layout, "ДАЛЕЕ В ОЧЕРЕДИ (НАЖМИ НА ТРЕК ДЛЯ ЗАПУСКА)", 20.0, contentW);

    let listBox: ref<inkCanvas> = new inkCanvas();
    listBox.SetName(n"ywLibListBox");
    listBox.SetSize(new Vector2(contentW, 836.0));
    listBox.SetMargin(new inkMargin(0.0, 12.0, 0.0, 0.0));
    listBox.Reparent(layout);

    let emptyText: ref<inkText> = this.MakeText(n"ywLibEmpty", "Очередь загружается...", 30, n"Regular", new HDRColor(0.64, 0.74, 0.84, 0.92));
    emptyText.SetAnchor(inkEAnchor.TopLeft);
    emptyText.SetAnchorPoint(new Vector2(0.0, 0.0));
    emptyText.SetMargin(new inkMargin(12.0, 24.0, 12.0, 0.0));
    emptyText.SetSize(new Vector2(contentW - 24.0, 48.0));
    emptyText.SetFitToContent(false);
    emptyText.SetHorizontalAlignment(textHorizontalAlignment.Left);
    emptyText.SetVisible(false);
    emptyText.Reparent(listBox);
    this.m_libEmptyText = emptyText;

    let qIdx: Int32 = 0;
    while qIdx < 8 {
      let rowBox: ref<inkCanvas> = new inkCanvas();
      rowBox.SetName(StringToName(s"ywQRow_\(qIdx)"));
      rowBox.SetAnchor(inkEAnchor.TopLeft);
      rowBox.SetAnchorPoint(new Vector2(0.0, 0.0));
      rowBox.SetMargin(new inkMargin(0.0, Cast<Float>(qIdx) * 104.0, 0.0, 0.0));
      rowBox.SetSize(new Vector2(contentW, 94.0));
      rowBox.SetInteractive(true);
      rowBox.SetVisible(false);
      rowBox.Reparent(listBox);

      let rowBg: ref<inkRectangle> = new inkRectangle();
      rowBg.SetName(n"bg");
      rowBg.SetAnchor(inkEAnchor.Fill);
      rowBg.SetTintColor(new HDRColor(0.075, 0.095, 0.14, 0.90));
      rowBg.Reparent(rowBox);

      let rowBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
      rowBorder.Build(rowBox, contentW, 94.0, 1.8, new HDRColor(0.24, 0.32, 0.44, 0.72));

      let numText: ref<inkText> = this.MakeText(n"num", s"0\(qIdx + 1)", 28, n"Semi-Bold", new HDRColor(0.37, 0.96, 1.0, 0.88));
      numText.SetAnchor(inkEAnchor.CenterLeft);
      numText.SetAnchorPoint(new Vector2(0.0, 0.5));
      numText.SetMargin(new inkMargin(22.0, 0.0, 0.0, 0.0));
      numText.SetSize(new Vector2(64.0, 44.0));
      numText.SetFitToContent(false);
      numText.SetHorizontalAlignment(textHorizontalAlignment.Left);
      numText.Reparent(rowBox);

      let qTitle: ref<inkText> = this.MakeText(n"title", "", 30, n"Semi-Bold", new HDRColor(0.95, 0.97, 1.0, 0.98));
      qTitle.SetAnchor(inkEAnchor.TopLeft);
      qTitle.SetAnchorPoint(new Vector2(0.0, 0.0));
      qTitle.SetMargin(new inkMargin(96.0, 13.0, 140.0, 0.0));
      qTitle.SetSize(new Vector2(contentW - 240.0, 36.0));
      qTitle.SetFitToContent(false);
      qTitle.SetHorizontalAlignment(textHorizontalAlignment.Left);
      qTitle.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
      qTitle.Reparent(rowBox);

      let qArtist: ref<inkText> = this.MakeText(n"artist", "", 24, n"Regular", new HDRColor(0.68, 0.78, 0.88, 0.92));
      qArtist.SetAnchor(inkEAnchor.TopLeft);
      qArtist.SetAnchorPoint(new Vector2(0.0, 0.0));
      qArtist.SetMargin(new inkMargin(96.0, 52.0, 140.0, 0.0));
      qArtist.SetSize(new Vector2(contentW - 240.0, 30.0));
      qArtist.SetFitToContent(false);
      qArtist.SetHorizontalAlignment(textHorizontalAlignment.Left);
      qArtist.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
      qArtist.Reparent(rowBox);

      let qDur: ref<inkText> = this.MakeText(n"dur", "", 25, n"Medium", new HDRColor(0.60, 0.72, 0.84, 0.90));
      qDur.SetAnchor(inkEAnchor.CenterRight);
      qDur.SetAnchorPoint(new Vector2(1.0, 0.5));
      qDur.SetMargin(new inkMargin(0.0, 0.0, 24.0, 0.0));
      qDur.SetSize(new Vector2(110.0, 36.0));
      qDur.SetFitToContent(false);
      qDur.SetHorizontalAlignment(textHorizontalAlignment.Right);
      qDur.Reparent(rowBox);

      let qr: ref<YandexWaveQueueRow> = new YandexWaveQueueRow();
      qr.root = rowBox;
      qr.bg = rowBg;
      qr.border = rowBorder;
      qr.numText = numText;
      qr.titleText = qTitle;
      qr.artistText = qArtist;
      qr.durText = qDur;
      qr.index = qIdx;
      ArrayPush(this.m_queueRows, qr);

      let qClick: ref<YandexWavePanelClick> = new YandexWavePanelClick();
      qClick.panel = this;
      qClick.row = 6;
      qClick.col = qIdx;
      ArrayPush(this.m_clicks, qClick);

      rowBox.RegisterToCallback(n"OnRelease", qClick, n"OnRelease");
      rowBox.RegisterToCallback(n"OnHoverOver", qClick, n"OnHoverOver");
      rowBox.RegisterToCallback(n"OnHoverOut", qClick, n"OnHoverOut");

      qIdx += 1;
    }

    // Bottom action row (1072 = 528 + 16 + 528)
    let row7: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow7", 18.0);
    this.AddButton(row7, 7, 0, "СЛЕДУЮЩИЙ ТРЕК >>", "lib_skip", 528.0, 86.0, 28, 0.0);
    this.AddButton(row7, 7, 1, "ОБНОВИТЬ ОЧЕРЕДЬ", "lib_refresh", 528.0, 86.0, 28, 16.0);
  }

  public func IsShown() -> Bool {
    let anyVis: Bool = (this.m_visible && IsDefined(this.m_playerRoot) && this.m_playerRoot.IsVisible())
      || (this.m_libraryVisible && IsDefined(this.m_libraryRoot) && this.m_libraryRoot.IsVisible());
    return anyVis;
  }

  public func SetPanelsState(showRadioportPanels: Bool, showLibraryQueue: Bool) -> Void {
    if this.m_closed {
      showRadioportPanels = false;
      showLibraryQueue = false;
    }
    if Equals(showRadioportPanels, this.m_visible) && Equals(showLibraryQueue, this.m_libraryVisible) {
      if (showRadioportPanels || showLibraryQueue) && !this.m_hasPollDelay {
        this.StartPolling();
      }
      return;
    }

    this.m_visible = showRadioportPanels;
    this.m_libraryVisible = showLibraryQueue;

    if IsDefined(this.m_settingsRoot) {
      this.m_settingsRoot.SetVisible(showRadioportPanels);
    }
    if IsDefined(this.m_playerRoot) {
      this.m_playerRoot.SetVisible(showRadioportPanels);
    }
    if IsDefined(this.m_libraryRoot) {
      this.m_libraryRoot.SetVisible(showLibraryQueue);
    }

    if showRadioportPanels || showLibraryQueue {
      this.Refresh(true);
      this.UpdateVisuals();
      this.StartPolling();
    } else {
      this.m_hoverRow = -1;
      this.m_hoverCol = -1;
      this.StopPolling();
    }
  }

  public func SetPanelVisible(show: Bool) -> Void {
    this.SetPanelsState(show, false);
  }

  public func Shutdown() -> Void {
    this.m_closed = true;
    this.m_visible = false;
    this.m_libraryVisible = false;
    this.m_proceedHeld = false;
    this.StopPolling();
    for btn in this.m_buttons {
      if IsDefined(btn.root) {
        btn.root.SetInteractive(false);
      }
    }
    for qr in this.m_queueRows {
      if IsDefined(qr.root) {
        qr.root.SetInteractive(false);
      }
    }
    if IsDefined(this.m_settingsRoot) {
      this.m_settingsRoot.SetVisible(false);
    }
    if IsDefined(this.m_playerRoot) {
      this.m_playerRoot.SetVisible(false);
    }
    if IsDefined(this.m_libraryRoot) {
      this.m_libraryRoot.SetVisible(false);
    }
    this.m_owner = null;
  }

  public func OnPollTick(generation: Int32) -> Void {
    if generation != this.m_pollGen || this.m_closed {
      return;
    }
    this.m_hasPollDelay = false;

    if !IsDefined(this.m_owner) {
      this.SetPanelsState(false, false);
      return;
    }
    let tab: Int32 = this.m_owner.RadioXLTabShown();
    if tab != 0 && tab != 1 {
      this.SetPanelsState(false, false);
      return;
    }
    if !this.m_visible && !this.m_libraryVisible {
      return;
    }

    this.m_animStep += 1;
    this.Refresh(false);
    this.UpdatePlaybackBar();
    this.ArmPoll();
  }

  public func OnButtonClick(row: Int32, col: Int32) -> Void {
    if this.m_closed || (!this.m_visible && !this.m_libraryVisible) {
      return;
    }
    let elapsed: Float = this.Now() - this.m_proceedAt;
    if (this.m_proceedHeld && elapsed < 2.0) || elapsed < 0.25 {
      return;
    }
    this.ActivateCell(row, col);
  }

  public func OnButtonHover(row: Int32, col: Int32, over: Bool) -> Void {
    if this.m_closed || (!this.m_visible && !this.m_libraryVisible) {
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
    if row == 6 {
      // Library tab: Play clicked queued track
      if col >= 0 && col < YandexWaveBridge.GetQueueCount() {
        if IsDefined(this.m_owner) {
          this.m_owner.PlaySound(n"Button", n"OnPress");
        }
        YandexWaveBridge.PlayQueuedTrack(col);
        this.Refresh(true);
        this.UpdateVisuals();
      }
      return;
    }

    let btn: ref<YandexWavePanelButton> = this.FindButton(row, col);
    if !IsDefined(btn) {
      return;
    }

    if IsDefined(this.m_owner) {
      this.m_owner.PlaySound(n"Button", n"OnPress");
    }

    if row == 0 {
      // Right panel: Standard Player transport + Prev + Like
      if col == 0 {
        YandexWaveBridge.Previous();
      } else if col == 1 {
        YandexWaveBridge.ToggleUserPause();
      } else if col == 2 {
        YandexWaveBridge.Skip();
      } else if col == 3 {
        YandexWaveBridge.ToggleLike();
      } else if col == 4 {
        YandexWaveBridge.Reconnect();
      }
    } else if row == 8 {
      // Left panel: Source & Bitrate
      if col == 0 {
        YandexWaveBridge.SetSourceWave();
      } else if col == 1 {
        YandexWaveBridge.SetSourceLikes();
      } else if col == 2 {
        let pCount: Int32 = YandexWaveBridge.GetPlaylistCount();
        if pCount > 0 {
          if Equals(YandexWaveBridge.GetSourceType(), "playlist") {
            this.m_playlistCursor = (this.m_playlistCursor + 1) % pCount;
          } else {
            this.m_playlistCursor = this.m_playlistCursor % pCount;
          }
          YandexWaveBridge.SelectPlaylist(this.m_playlistCursor);
        }
      } else if col == 3 {
        YandexWaveBridge.ToggleBitrate();
      }
    } else if row == 4 {
      // Left panel: Token controls
      if col == 0 {
        YandexWaveBridge.OpenTokenBrowser();
      } else if col == 1 {
        YandexWaveBridge.PasteTokenFromClipboard();
      } else if col == 2 {
        YandexWaveBridge.Reconnect();
      }
    } else if row == 5 {
      // Right panel: Combat / Everywhere radio toggle
      let sync = YandexWaveRadioSync.Get();
      if IsDefined(sync) {
        sync.ToggleCombatRadioMode();
      }
    } else if row == 7 {
      // Library tab bottom actions
      if col == 0 {
        YandexWaveBridge.Skip();
      } else if col == 1 {
        YandexWaveBridge.Reconnect();
      }
    } else {
      // Left panel: Wave settings (rows 1, 2, 3)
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
    let tokenMsg: String = YandexWaveBridge.GetTokenActionMessage();
    if !force && this.m_hasRevision && rev == this.m_lastRevision {
      this.UpdateTokenCard(YandexWaveBridge.GetStatusCode(), tokenMsg);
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
      let audioBlocked: Bool = Equals(
        RadioXLAPI.StreamState(YandexWaveLabels.StationCName()),
        RadioXLStreamState.Blocked
      );
      if audioBlocked {
        this.m_infoText.SetText("Нет звука: включи allowHttpConnections=true в AudioXL.ini");
        this.m_infoText.SetTintColor(new HDRColor(0.95, 0.36, 0.36, 0.98));
      } else if (status == 2 || status == 3 || status == 4) && StrLen(errMsg) > 0 {
        this.m_infoText.SetText(errMsg);
        this.m_infoText.SetTintColor(new HDRColor(0.95, 0.36, 0.36, 0.95));
      } else {
        let srcType: String = YandexWaveBridge.GetSourceType();
        let srcLabel: String = YandexWaveBridge.GetActiveSourceLabel();
        let br: Int32 = YandexWaveBridge.GetBitrateKbps();
        if Equals(srcType, "wave") {
          this.m_infoText.SetText(
            YandexWaveLabels.MoodLabel(mood)
            + "  |  "
            + YandexWaveLabels.DiversityLabel(diversity)
            + "  |  "
            + YandexWaveLabels.LanguageLabel(language)
            + s"  |  \(br) kbps"
          );
        } else {
          this.m_infoText.SetText(srcLabel + s"  |  \(br) kbps");
        }
        this.m_infoText.SetTintColor(new HDRColor(0.58, 0.72, 0.84, 0.94));
      }
    }

    this.UpdateTokenCard(status, tokenMsg);
    this.UpdateLibraryQueue(status, title, artist, errMsg);
    this.UpdatePlaybackBar();
    this.UpdateVisuals();
  }

  private func UpdateLibraryQueue(status: Int32, title: String, artist: String, errMsg: String) -> Void {
    let qCount: Int32 = YandexWaveBridge.GetQueueCount();
    let hasTrack: Bool = StrLen(title) > 0 || StrLen(artist) > 0;
    let curDur: Int32 = YandexWaveBridge.GetTrackDurationSeconds();

    if IsDefined(this.m_libCountText) {
      this.m_libCountText.SetText(s"В ОЧЕРЕДИ: \(qCount)");
    }
    if IsDefined(this.m_libNowTitle) {
      this.m_libNowTitle.SetText(hasTrack ? this.NonEmpty(title, "Моя волна") : YandexWaveLabels.StatusLabel(status));
    }
    if IsDefined(this.m_libNowArtist) {
      this.m_libNowArtist.SetText(hasTrack ? this.NonEmpty(artist, "Яндекс Музыка") : (StrLen(errMsg) > 0 ? errMsg : "Яндекс Музыка"));
    }
    if IsDefined(this.m_libNowDur) {
      this.m_libNowDur.SetText(curDur > 0 ? this.FormatTime(curDur) : "LIVE");
    }

    if IsDefined(this.m_libEmptyText) {
      if qCount == 0 {
        if (status == 2 || status == 3 || status == 4) && StrLen(errMsg) > 0 {
          this.m_libEmptyText.SetText(errMsg);
          this.m_libEmptyText.SetTintColor(new HDRColor(0.95, 0.36, 0.36, 0.95));
        } else {
          this.m_libEmptyText.SetText("Загружаю очередь треков «Моей волны»...");
          this.m_libEmptyText.SetTintColor(new HDRColor(0.64, 0.74, 0.84, 0.92));
        }
        this.m_libEmptyText.SetVisible(true);
      } else {
        this.m_libEmptyText.SetVisible(false);
      }
    }

    for qr in this.m_queueRows {
      if qr.index < qCount {
        let qt: String = YandexWaveBridge.GetQueueTrackTitle(qr.index);
        let qa: String = YandexWaveBridge.GetQueueTrackArtist(qr.index);
        let qd: Int32 = YandexWaveBridge.GetQueueTrackDurationSeconds(qr.index);
        if IsDefined(qr.titleText) { qr.titleText.SetText(this.NonEmpty(qt, "Трек")); }
        if IsDefined(qr.artistText) { qr.artistText.SetText(this.NonEmpty(qa, "Яндекс Музыка")); }
        if IsDefined(qr.durText) { qr.durText.SetText(qd > 0 ? this.FormatTime(qd) : ""); }
        if IsDefined(qr.root) { qr.root.SetVisible(true); }
      } else {
        if IsDefined(qr.root) { qr.root.SetVisible(false); }
      }
    }
  }

  private func UpdateTokenCard(status: Int32, tokenMsg: String) -> Void {
    let hasTok: Bool = YandexWaveBridge.HasToken();
    let masked: String = YandexWaveBridge.GetMaskedToken();

    if IsDefined(this.m_tokenBadge) {
      if !hasTok || status == 2 {
        this.m_tokenBadge.SetText("НЕ ЗАДАН");
        this.m_tokenBadge.SetTintColor(new HDRColor(0.95, 0.30, 0.32, 0.98));
      } else if status == 3 {
        this.m_tokenBadge.SetText("ОШИБКА ТОКЕНА");
        this.m_tokenBadge.SetTintColor(new HDRColor(0.95, 0.30, 0.32, 0.98));
      } else {
        this.m_tokenBadge.SetText("НАСТРОЕН");
        this.m_tokenBadge.SetTintColor(new HDRColor(0.37, 0.96, 1.0, 0.96));
      }
    }

    if IsDefined(this.m_tokenDetail) {
      if StrLen(tokenMsg) > 0 {
        this.m_tokenDetail.SetText(tokenMsg);
        this.m_tokenDetail.SetTintColor(new HDRColor(0.96, 0.88, 0.42, 0.96));
      } else if hasTok {
        this.m_tokenDetail.SetText("Токен: " + masked);
        this.m_tokenDetail.SetTintColor(new HDRColor(0.86, 0.92, 0.98, 0.96));
      } else {
        this.m_tokenDetail.SetText("Нажми «ОТКРЫТЬ В БРАУЗЕРЕ», скопируй URL и нажми «ВСТАВИТЬ»");
        this.m_tokenDetail.SetTintColor(new HDRColor(0.95, 0.46, 0.46, 0.96));
      }
    }
  }

  private func UpdatePlaybackBar() -> Void {
    let elapsed: Int32 = YandexWaveBridge.GetTrackElapsedSeconds();
    let duration: Int32 = YandexWaveBridge.GetTrackDurationSeconds();
    let status: Int32 = YandexWaveBridge.GetStatusCode();
    let playing: Bool = status == 0 && !YandexWaveBridge.IsUserPaused();

    if IsDefined(this.m_elapsedText) {
      this.m_elapsedText.SetText(this.FormatTime(elapsed));
    }
    if IsDefined(this.m_durationText) {
      this.m_durationText.SetText(duration > 0 ? this.FormatTime(duration) : "LIVE");
    }
    if IsDefined(this.m_progressFill) {
      let ratio: Float = 0.0;
      if duration > 0 {
        ratio = ClampF(Cast<Float>(elapsed) / Cast<Float>(duration), 0.0, 1.0);
      } else if playing {
        ratio = 1.0;
      }
      this.m_progressFill.SetSize(new Vector2(1072.0 * ratio, 12.0));
    }

    // Animate 9 visualizer bars smoothly while live
    let n: Int32 = ArraySize(this.m_eqBars);
    let i: Int32 = 0;
    while i < n {
      let bar: wref<inkRectangle> = this.m_eqBars[i];
      if IsDefined(bar) {
        let h: Float = 14.0;
        if playing {
          let phase: Int32 = (this.m_animStep + (i * 3)) % 8;
          if phase == 0 { h = 34.0; }
          else if phase == 1 { h = 62.0; }
          else if phase == 2 { h = 88.0; }
          else if phase == 3 { h = 54.0; }
          else if phase == 4 { h = 76.0; }
          else if phase == 5 { h = 42.0; }
          else if phase == 6 { h = 68.0; }
          else { h = 28.0; }
        }
        bar.SetSize(new Vector2(24.0, h));
      }
      i += 1;
    }
  }

  private func FormatTime(totalSec: Int32) -> String {
    let clamped: Int32 = totalSec < 0 ? 0 : totalSec;
    let mins: Int32 = clamped / 60;
    let secs: Int32 = clamped % 60;
    let mStr: String = mins < 10 ? s"0\(mins)" : s"\(mins)";
    let sStr: String = secs < 10 ? s"0\(secs)" : s"\(secs)";
    return mStr + ":" + sStr;
  }

  private func UpdateVisuals() -> Void {
    let paused: Bool = YandexWaveBridge.IsUserPaused();
    let liked: Bool = YandexWaveBridge.IsLiked();
    let canPrev: Bool = YandexWaveBridge.CanGoPrevious();
    let srcType: String = this.NonEmpty(YandexWaveBridge.GetSourceType(), "wave");
    let pCount: Int32 = YandexWaveBridge.GetPlaylistCount();
    let br: Int32 = YandexWaveBridge.GetBitrateKbps();
    let sync = YandexWaveRadioSync.Get();
    let combatMode: Bool = IsDefined(sync) && sync.IsCombatRadioMode();
    let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
    let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
    let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");

    for btn in this.m_buttons {
      let active: Bool = false;
      if btn.row == 0 {
        if btn.col == 1 {
          active = paused;
          if IsDefined(btn.label) { btn.label.SetText(paused ? "ИГРАТЬ >" : "ПАУЗА ||"); }
        } else if btn.col == 3 {
          active = liked;
          if IsDefined(btn.label) { btn.label.SetText(liked ? "В ЛЮБИМОМ" : "ЛАЙК"); }
        }
      } else if btn.row == 8 {
        if btn.col == 0 {
          active = Equals(srcType, "wave");
        } else if btn.col == 1 {
          active = Equals(srcType, "likes");
        } else if btn.col == 2 {
          active = Equals(srcType, "playlist");
          if IsDefined(btn.label) {
            if pCount > 0 {
              if active {
                btn.label.SetText(YandexWaveBridge.GetActiveSourceLabel());
              } else {
                btn.label.SetText(s"ПЛЕЙЛИСТЫ (\(pCount)) >");
              }
            } else {
              btn.label.SetText("НЕТ ПЛЕЙЛИСТОВ");
            }
          }
        } else if btn.col == 3 {
          active = br >= 320;
          if IsDefined(btn.label) { btn.label.SetText(s"\(br) KBPS"); }
        }
      } else if btn.row == 1 {
        active = Equals(srcType, "wave") && Equals(btn.value, mood);
      } else if btn.row == 2 {
        active = Equals(srcType, "wave") && Equals(btn.value, diversity);
      } else if btn.row == 3 {
        active = Equals(srcType, "wave") && Equals(btn.value, language);
      } else if btn.row == 5 && btn.col == 0 {
        active = combatMode;
        if IsDefined(btn.label) {
          btn.label.SetText(combatMode ? "РАДИО В БОЮ И НА ЗАДАНИЯХ: ВКЛ" : "РАДИО В БОЮ И НА ЗАДАНИЯХ: ВЫКЛ");
        }
      }

      let hovered: Bool = this.m_hoverRow == btn.row && this.m_hoverCol == btn.col;
      let isGold: Bool = active && ((btn.row == 0 && (btn.col == 1 || btn.col == 3)) || (btn.row == 8 && btn.col == 3));
      let isDisabledPrev: Bool = btn.row == 0 && btn.col == 0 && !canPrev;

      if IsDefined(btn.bg) {
        if isGold {
          btn.bg.SetTintColor(new HDRColor(0.32, 0.24, 0.08, 0.95));
        } else if active {
          btn.bg.SetTintColor(new HDRColor(0.10, 0.30, 0.36, 0.95));
        } else if hovered && !isDisabledPrev {
          btn.bg.SetTintColor(new HDRColor(0.18, 0.24, 0.34, 0.95));
        } else {
          btn.bg.SetTintColor(new HDRColor(0.085, 0.105, 0.155, isDisabledPrev ? 0.45 : 0.90));
        }
      }

      if IsDefined(btn.border) {
        if hovered && !isDisabledPrev {
          btn.border.SetColor(new HDRColor(0.95, 0.97, 1.0, 0.96));
          btn.border.SetThickness(3.0);
        } else if isGold {
          btn.border.SetColor(new HDRColor(1.0, 0.85, 0.25, 0.96));
          btn.border.SetThickness(3.0);
        } else if active {
          btn.border.SetColor(new HDRColor(0.37, 0.96, 1.0, 0.96));
          btn.border.SetThickness(3.0);
        } else {
          btn.border.SetColor(new HDRColor(0.24, 0.32, 0.44, isDisabledPrev ? 0.35 : 0.75));
          btn.border.SetThickness(1.8);
        }
      }

      if IsDefined(btn.label) {
        if isDisabledPrev {
          btn.label.SetTintColor(new HDRColor(0.45, 0.50, 0.58, 0.55));
        } else if isGold {
          btn.label.SetTintColor(new HDRColor(1.0, 0.88, 0.32, 1.0));
        } else if active {
          btn.label.SetTintColor(new HDRColor(0.45, 0.98, 1.0, 1.0));
        } else if hovered {
          btn.label.SetTintColor(new HDRColor(1.0, 1.0, 1.0, 1.0));
        } else {
          btn.label.SetTintColor(new HDRColor(0.86, 0.90, 0.96, 0.96));
        }
      }
    }

    for qr in this.m_queueRows {
      let qHovered: Bool = this.m_hoverRow == 6 && this.m_hoverCol == qr.index;
      if IsDefined(qr.bg) {
        qr.bg.SetTintColor(qHovered
          ? new HDRColor(0.14, 0.24, 0.32, 0.96)
          : new HDRColor(0.075, 0.095, 0.14, 0.90));
      }
      if IsDefined(qr.border) {
        if qHovered {
          qr.border.SetColor(new HDRColor(0.45, 0.98, 1.0, 0.96));
          qr.border.SetThickness(2.5);
        } else {
          qr.border.SetColor(new HDRColor(0.24, 0.32, 0.44, 0.72));
          qr.border.SetThickness(1.8);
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
    let lbl: ref<inkText> = this.MakeText(n"ywSec", text, 26, n"Semi-Bold", new HDRColor(0.45, 0.86, 0.96, 0.88));
    lbl.SetSize(new Vector2(width, 32.0));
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
    if this.m_closed || (!this.m_visible && !this.m_libraryVisible) {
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

@addField(VehicleRadioPopupGameController)
private let m_yandexWavePinned: Bool;

@addMethod(VehicleRadioPopupGameController)
private func UpdateYandexWaveVisibility() -> Void {
  if !IsDefined(this.m_yandexWavePanel) {
    return;
  }
  let tab: Int32 = this.RadioXLTabShown();
  let showRadioport: Bool = (this.m_yandexWavePinned || this.m_yandexWaveSelected || YandexWaveBridge.IsStationActive())
    && tab == 0;
  let showLibrary: Bool = tab == 1;
  this.m_yandexWavePanel.SetPanelsState(showRadioport, showLibrary);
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
  this.m_yandexWavePinned = this.m_yandexWaveSelected || YandexWaveBridge.IsStationActive();
  this.UpdateYandexWaveVisibility();
  return result;
}

@wrapMethod(VehicleRadioPopupGameController)
protected func OnClose() -> Void {
  if IsDefined(this.m_yandexWavePanel) {
    this.m_yandexWavePanel.Shutdown();
    this.m_yandexWavePanel = null;
  }
  this.m_yandexWaveSelected = false;
  this.m_yandexWavePinned = false;
  wrappedMethod();
}

@wrapMethod(VehicleRadioPopupGameController)
protected func Select(previous: ref<inkVirtualCompoundItemController>, next: ref<inkVirtualCompoundItemController>) -> Void {
  wrappedMethod(previous, next);
  let row: wref<RadioStationListItemController> = next as RadioStationListItemController;
  this.m_yandexWaveSelected = IsDefined(row) && row.IsYandexWaveStation();
  if this.m_yandexWaveSelected || YandexWaveBridge.IsStationActive() {
    this.m_yandexWavePinned = true;
  }
  this.UpdateYandexWaveVisibility();
}

@wrapMethod(VehicleRadioPopupGameController)
protected cb func OnAction(action: ListenerAction, consumer: ListenerActionConsumer) -> Bool {
  if IsDefined(this.m_yandexWavePanel) {
    let tab: Int32 = this.RadioXLTabShown();
    if tab != 0 && tab != 1 {
      if this.m_yandexWavePanel.IsShown() {
        this.m_yandexWavePanel.SetPanelsState(false, false);
      }
    } else if this.m_yandexWavePanel.IsShown() {
      this.m_yandexWavePanel.TrackProceed(action);
    }
  }
  return wrappedMethod(action, consumer);
}

@wrapMethod(VehicleRadioPopupGameController)
public func RadioXLShowTab(next: Int32, dir: Int32) -> Void {
  wrappedMethod(next, dir);
  this.UpdateYandexWaveVisibility();
}
