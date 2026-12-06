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
    if IsDefined(this.m_top) {
      this.m_top.SetSize(new Vector2(this.m_width, thickness));
    }
    if IsDefined(this.m_bottom) {
      this.m_bottom.SetSize(new Vector2(this.m_width, thickness));
    }
    if IsDefined(this.m_left) {
      this.m_left.SetSize(new Vector2(thickness, this.m_height));
    }
    if IsDefined(this.m_right) {
      this.m_right.SetSize(new Vector2(thickness, this.m_height));
    }
  }

  public func SetColor(color: HDRColor) -> Void {
    if IsDefined(this.m_top) {
      this.m_top.SetTintColor(color);
    }
    if IsDefined(this.m_bottom) {
      this.m_bottom.SetTintColor(color);
    }
    if IsDefined(this.m_left) {
      this.m_left.SetTintColor(color);
    }
    if IsDefined(this.m_right) {
      this.m_right.SetTintColor(color);
    }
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
  private let m_outerBorder: ref<YandexWaveBorder>;
  private let m_focusBadge: wref<inkText>;
  private let m_statusText: wref<inkText>;
  private let m_trackTitle: wref<inkText>;
  private let m_trackArtist: wref<inkText>;
  private let m_infoText: wref<inkText>;
  private let m_hintText: wref<inkText>;
  private let m_buttons: array<ref<YandexWavePanelButton>>;
  private let m_clicks: array<ref<YandexWavePanelClick>>;

  private let m_visible: Bool;
  private let m_focused: Bool;
  private let m_closed: Bool;
  private let m_focusRow: Int32;
  private let m_focusCol: Int32;
  private let m_hoverRow: Int32;
  private let m_hoverCol: Int32;

  private let m_hasRevision: Bool;
  private let m_lastRevision: Uint64;
  private let m_pollGen: Int32;
  private let m_pollDelayId: DelayID;
  private let m_hasPollDelay: Bool;
  private let m_proceedAt: Float;
  private let m_proceedHeld: Bool;
  private let m_swallowCancelRelease: Bool;
  private let m_swallowLeftVolume: Bool;
  private let m_swallowLeftVolumeAt: Float;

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

    let root: ref<inkCanvas> = new inkCanvas();
    root.SetName(n"yandexWavePanel");
    root.SetAnchor(inkEAnchor.Centered);
    root.SetAnchorPoint(new Vector2(0.5, 0.5));
    root.SetTranslation(new Vector2(600.0, 0.0));
    root.SetSize(new Vector2(520.0, 620.0));
    root.SetVisible(false);
    root.Reparent(host, -1);
    this.m_root = root;

    let bg: ref<inkRectangle> = new inkRectangle();
    bg.SetName(n"ywBg");
    bg.SetAnchor(inkEAnchor.Fill);
    bg.SetTintColor(new HDRColor(0.05, 0.06, 0.09, 0.92));
    bg.Reparent(root);

    let topAccent: ref<inkRectangle> = new inkRectangle();
    topAccent.SetName(n"ywTopAccent");
    topAccent.SetAnchor(inkEAnchor.TopFillHorizontaly);
    topAccent.SetSize(new Vector2(520.0, 4.0));
    topAccent.SetTintColor(new HDRColor(0.95, 0.24, 0.29, 0.95));
    topAccent.Reparent(root);

    let outerBorder: ref<YandexWaveBorder> = new YandexWaveBorder();
    outerBorder.Build(root, 520.0, 620.0, 2.0, new HDRColor(0.37, 0.96, 1.0, 0.45));
    this.m_outerBorder = outerBorder;

    let layout: ref<inkVerticalPanel> = new inkVerticalPanel();
    layout.SetName(n"ywLayout");
    layout.SetAnchor(inkEAnchor.Fill);
    layout.SetMargin(new inkMargin(20.0, 16.0, 20.0, 14.0));
    layout.Reparent(root);

    // Header row
    let header: ref<inkCanvas> = new inkCanvas();
    header.SetName(n"ywHeader");
    header.SetSize(new Vector2(480.0, 34.0));
    header.Reparent(layout);

    let title: ref<inkText> = this.MakeText(n"ywTitle", "МОЯ ВОЛНА", 26, n"Semi-Bold", new HDRColor(0.95, 0.24, 0.29, 1.0));
    title.SetAnchor(inkEAnchor.CenterLeft);
    title.SetAnchorPoint(new Vector2(0.0, 0.5));
    title.SetHorizontalAlignment(textHorizontalAlignment.Left);
    title.SetVerticalAlignment(textVerticalAlignment.Center);
    title.SetSize(new Vector2(210.0, 34.0));
    title.Reparent(header);

    let focusBadge: ref<inkText> = this.MakeText(n"ywFocusBadge", "", 15, n"Medium", new HDRColor(0.95, 0.24, 0.29, 0.95));
    focusBadge.SetAnchor(inkEAnchor.Centered);
    focusBadge.SetAnchorPoint(new Vector2(0.5, 0.5));
    focusBadge.SetHorizontalAlignment(textHorizontalAlignment.Center);
    focusBadge.SetVerticalAlignment(textVerticalAlignment.Center);
    focusBadge.SetSize(new Vector2(120.0, 30.0));
    focusBadge.Reparent(header);
    this.m_focusBadge = focusBadge;

    let statusText: ref<inkText> = this.MakeText(n"ywStatus", "ЗАГРУЗКА...", 17, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.85));
    statusText.SetAnchor(inkEAnchor.CenterRight);
    statusText.SetAnchorPoint(new Vector2(1.0, 0.5));
    statusText.SetHorizontalAlignment(textHorizontalAlignment.Right);
    statusText.SetVerticalAlignment(textVerticalAlignment.Center);
    statusText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    statusText.SetSize(new Vector2(180.0, 34.0));
    statusText.Reparent(header);
    this.m_statusText = statusText;

    this.AddDivider(layout, 6.0, 10.0, new HDRColor(0.37, 0.96, 1.0, 0.35));

    // Now Playing block
    let nowCap: ref<inkText> = this.MakeText(n"ywNowCap", "СЕЙЧАС ИГРАЕТ", 15, n"Medium", new HDRColor(0.37, 0.96, 1.0, 0.72));
    nowCap.SetSize(new Vector2(480.0, 20.0));
    nowCap.SetHorizontalAlignment(textHorizontalAlignment.Left);
    nowCap.Reparent(layout);

    let trackTitle: ref<inkText> = this.MakeText(n"ywTrackTitle", "Моя волна", 24, n"Semi-Bold", new HDRColor(0.95, 0.97, 1.0, 1.0));
    trackTitle.SetSize(new Vector2(480.0, 52.0));
    trackTitle.SetMargin(new inkMargin(0.0, 2.0, 0.0, 0.0));
    trackTitle.SetHorizontalAlignment(textHorizontalAlignment.Left);
    trackTitle.SetVerticalAlignment(textVerticalAlignment.Top);
    trackTitle.SetWrapping(true, 480.0, textWrappingPolicy.Default);
    trackTitle.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    trackTitle.Reparent(layout);
    this.m_trackTitle = trackTitle;

    let trackArtist: ref<inkText> = this.MakeText(n"ywTrackArtist", "", 19, n"Regular", new HDRColor(0.74, 0.80, 0.88, 1.0));
    trackArtist.SetSize(new Vector2(480.0, 28.0));
    trackArtist.SetMargin(new inkMargin(0.0, 2.0, 0.0, 0.0));
    trackArtist.SetHorizontalAlignment(textHorizontalAlignment.Left);
    trackArtist.SetVerticalAlignment(textVerticalAlignment.Center);
    trackArtist.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    trackArtist.Reparent(layout);
    this.m_trackArtist = trackArtist;

    let infoText: ref<inkText> = this.MakeText(n"ywInfo", "", 16, n"Regular", new HDRColor(0.58, 0.68, 0.78, 0.9));
    infoText.SetSize(new Vector2(480.0, 24.0));
    infoText.SetMargin(new inkMargin(0.0, 2.0, 0.0, 0.0));
    infoText.SetHorizontalAlignment(textHorizontalAlignment.Left);
    infoText.SetVerticalAlignment(textVerticalAlignment.Center);
    infoText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    infoText.Reparent(layout);
    this.m_infoText = infoText;

    this.AddDivider(layout, 8.0, 12.0, new HDRColor(1.0, 1.0, 1.0, 0.14));

    // Row 0: Actions
    let row0: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow0", 0.0);
    this.AddButton(row0, 0, 0, "♥ Лайк", "like", 154.0, 46.0, 19, 0.0);
    this.AddButton(row0, 0, 1, "✕ Дизлайк", "dislike", 154.0, 46.0, 19, 8.0);
    this.AddButton(row0, 0, 2, "⏭ Скип", "skip", 156.0, 46.0, 19, 8.0);

    // Row 1: Настроение
    this.AddSectionLabel(layout, "НАСТРОЕНИЕ", 14.0);
    let row1: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow1", 4.0);
    this.AddButton(row1, 1, 0, "Всё", "all", 62.0, 42.0, 18, 0.0);
    this.AddButton(row1, 1, 1, "Бодрое", "active", 92.0, 42.0, 18, 6.0);
    this.AddButton(row1, 1, 2, "Весёлое", "fun", 98.0, 42.0, 18, 6.0);
    this.AddButton(row1, 1, 3, "Спокойное", "calm", 108.0, 42.0, 18, 6.0);
    this.AddButton(row1, 1, 4, "Грустное", "sad", 96.0, 42.0, 18, 6.0);

    // Row 2: Характер
    this.AddSectionLabel(layout, "ХАРАКТЕР", 12.0);
    let row2: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow2", 4.0);
    this.AddButton(row2, 2, 0, "Обычный", "default", 106.0, 42.0, 18, 0.0);
    this.AddButton(row2, 2, 1, "Любимое", "favorite", 108.0, 42.0, 18, 8.0);
    this.AddButton(row2, 2, 2, "Популярное", "popular", 122.0, 42.0, 18, 8.0);
    this.AddButton(row2, 2, 3, "Незнакомое", "discover", 120.0, 42.0, 18, 8.0);

    // Row 3: Язык
    this.AddSectionLabel(layout, "ЯЗЫК", 12.0);
    let row3: ref<inkHorizontalPanel> = this.MakeRow(layout, n"ywRow3", 4.0);
    this.AddButton(row3, 3, 0, "Любой", "any", 130.0, 42.0, 18, 0.0);
    this.AddButton(row3, 3, 1, "Русский", "russian", 145.0, 42.0, 18, 10.0);
    this.AddButton(row3, 3, 2, "Иностранный", "not-russian", 185.0, 42.0, 18, 10.0);

    this.AddDivider(layout, 14.0, 8.0, new HDRColor(1.0, 1.0, 1.0, 0.14));

    let hintText: ref<inkText> = this.MakeText(n"ywHint", "[→ / Tab] Настроить волну", 17, n"Medium", new HDRColor(0.68, 0.76, 0.85, 0.9));
    hintText.SetSize(new Vector2(480.0, 30.0));
    hintText.SetHorizontalAlignment(textHorizontalAlignment.Left);
    hintText.SetVerticalAlignment(textVerticalAlignment.Center);
    hintText.SetOverflowPolicy(textOverflowPolicy.AdjustToSize);
    hintText.Reparent(layout);
    this.m_hintText = hintText;

    this.Refresh(true);
    this.UpdateVisuals();
  }

  public func IsShown() -> Bool {
    return this.m_visible && IsDefined(this.m_root) && this.m_root.IsVisible();
  }

  public func IsFocused() -> Bool {
    return this.m_focused;
  }

  public func SetPanelVisible(show: Bool) -> Void {
    if this.m_closed {
      show = false;
    }
    if Equals(show, this.m_visible) {
      if show && !this.m_hasPollDelay {
        this.StartPolling();
      }
      if !show {
        this.ExitPanelFocus();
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
      this.ExitPanelFocus();
    }
  }

  public func EnterPanelFocus() -> Void {
    if this.m_closed || !this.m_visible {
      return;
    }
    this.m_focused = true;
    this.m_swallowCancelRelease = false;
    this.m_swallowLeftVolume = false;
    this.m_focusRow = Clamp(this.m_focusRow, 0, 3);
    this.m_focusCol = Clamp(this.m_focusCol, 0, this.RowLength(this.m_focusRow) - 1);

    let ts: ref<TimeSystem> = GameInstance.GetTimeSystem(this.SafeGameInstance());
    if IsDefined(ts) {
      ts.SetTimeDilation(n"YandexWaveMenu", 0.15);
    }

    this.PlayNavSound();
    this.UpdateVisuals();
  }

  public func ExitPanelFocus() -> Void {
    this.m_focused = false;
    let ts: ref<TimeSystem> = GameInstance.GetTimeSystem(this.SafeGameInstance());
    if IsDefined(ts) {
      ts.UnsetTimeDilation(n"YandexWaveMenu");
    }
    if !this.m_closed {
      this.UpdateVisuals();
    }
  }

  public func Shutdown() -> Void {
    this.m_closed = true;
    this.m_visible = false;
    this.m_proceedHeld = false;
    this.m_swallowCancelRelease = false;
    this.m_swallowLeftVolume = false;
    this.StopPolling();
    if IsDefined(this.m_root) {
      this.m_root.SetVisible(false);
    }
    this.ExitPanelFocus();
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
      this.ExitPanelFocus();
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
    if !this.m_focused {
      this.EnterPanelFocus();
    }
    this.m_focusRow = Clamp(row, 0, 3);
    this.m_focusCol = Clamp(col, 0, this.RowLength(this.m_focusRow) - 1);
    this.ActivateCell(this.m_focusRow, this.m_focusCol);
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

  public func HandleAction(action: ListenerAction) -> Bool {
    let name: CName = ListenerAction.GetName(action);
    let type: gameinputActionType = ListenerAction.GetType(action);
    let press: Bool = Equals(type, gameinputActionType.BUTTON_PRESSED);
    let step: Bool = press || Equals(type, gameinputActionType.REPEAT);

    // Never leave slow-mo active on a non-Radioport tab or hidden panel.
    if !IsDefined(this.m_owner) || this.m_owner.RadioXLTabShown() != 0 || !this.m_visible {
      if this.m_focused {
        this.ExitPanelFocus();
      }
      return false;
    }

    // Swallow only the trailing release/repeat of the Esc/B press that exited panel focus.
    if Equals(name, n"cancel") {
      if press {
        this.m_swallowCancelRelease = false;
        if this.m_focused {
          this.ExitPanelFocus();
          this.PlayNavSound();
          this.m_swallowCancelRelease = true;
          return true;
        }
        return false;
      }
      if this.m_focused || this.m_swallowCancelRelease {
        if Equals(type, gameinputActionType.BUTTON_RELEASED) {
          this.m_swallowCancelRelease = false;
        }
        return true;
      }
      return false;
    }

    // Never hijack RadioXL tab switching (`prior_menu` / `next_menu`) when unfocused;
    // when focused, exit focus cleanly and let RadioXL handle the tab switch.
    if Equals(name, n"prior_menu") || Equals(name, n"next_menu") {
      if this.m_focused {
        this.ExitPanelFocus();
      }
      return false;
    }

    // Tab / X toggles between list mode and panel focus mode while Yandex Wave is highlighted.
    if Equals(name, n"popup_goto") {
      if press {
        if this.m_focused {
          this.ExitPanelFocus();
          this.PlayNavSound();
        } else {
          this.EnterPanelFocus();
        }
      }
      return true;
    }

    // `proceed` (Enter/F/Pad A) shares bindings with `click`; track it in both List and Focus
    // modes so a resting mouse cursor over a panel button cannot fire an unintended click.
    if Equals(name, n"proceed") {
      this.m_proceedAt = this.Now();
      if press {
        this.m_proceedHeld = true;
        if this.m_focused {
          this.ActivateCell(this.m_focusRow, this.m_focusCol);
        }
      } else if Equals(type, gameinputActionType.BUTTON_RELEASED) {
        this.m_proceedHeld = false;
      }
      return this.m_focused;
    }

    if !this.m_focused {
      if Equals(name, n"popup_moveRight") {
        if press {
          this.EnterPanelFocus();
        }
        return true;
      }
      // On keyboard/gamepad, Right Arrow and D-Pad Right fire both `popup_moveRight` and `radio_volume_up`.
      if Equals(name, n"radio_volume_up") {
        let keys: array<Int32> = ListenerAction.GetKey(action);
        if ArrayContains(keys, EnumInt(EInputKey.IK_Pad_DigitRight))
          || ArrayContains(keys, EnumInt(EInputKey.IK_Right)) {
          return true;
        }
      }
      // Exiting focus via `popup_moveLeft` (`IK_Left` / `IK_Pad_DigitLeft`) at col 0 must swallow the
      // paired `radio_volume_down` press/repeat/release while keeping `IK_A` active in List mode.
      if Equals(name, n"radio_volume_down") && this.m_swallowLeftVolume {
        let keys: array<Int32> = ListenerAction.GetKey(action);
        if ArrayContains(keys, EnumInt(EInputKey.IK_A)) {
          return false;
        }
        if press && this.Now() - this.m_swallowLeftVolumeAt >= 0.15 {
          this.m_swallowLeftVolume = false;
          return false;
        }
        if Equals(type, gameinputActionType.BUTTON_RELEASED) {
          this.m_swallowLeftVolume = false;
        }
        return true;
      }
      return false;
    }

    // Focused grid navigation & activation
    switch name {
      case n"popup_moveUp":
        if step {
          this.MoveVertical(-1);
        }
        return true;
      case n"popup_moveDown":
        if step {
          this.MoveVertical(1);
        }
        return true;
      case n"popup_moveLeft":
        if this.m_focusCol > 0 {
          if step {
            this.MoveHorizontal(-1);
          }
        } else if press {
          this.ExitPanelFocus();
          this.m_swallowLeftVolume = true;
          this.m_swallowLeftVolumeAt = this.Now();
          this.PlayNavSound();
        }
        return true;
      case n"popup_moveRight":
        if step {
          this.MoveHorizontal(1);
        }
        return true;
      case n"radio_volume_down":
      case n"radio_volume_up":
      case n"mouse_wheel":
        return true;
    }

    return false;
  }

  private func MoveVertical(delta: Int32) -> Void {
    let nextRow: Int32 = Clamp(this.m_focusRow + delta, 0, 3);
    if nextRow == this.m_focusRow {
      return;
    }
    this.m_focusRow = nextRow;
    this.m_focusCol = Clamp(this.m_focusCol, 0, this.RowLength(this.m_focusRow) - 1);
    this.PlayNavSound();
    this.UpdateVisuals();
  }

  private func MoveHorizontal(delta: Int32) -> Void {
    let maxCol: Int32 = this.RowLength(this.m_focusRow) - 1;
    let nextCol: Int32 = Clamp(this.m_focusCol + delta, 0, maxCol);
    if nextCol == this.m_focusCol {
      return;
    }
    this.m_focusCol = nextCol;
    this.PlayNavSound();
    this.UpdateVisuals();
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
      }
    } else if row == 1 {
      let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
      let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");
      YandexWaveBridge.SetWaveSettings(btn.value, diversity, language);
    } else if row == 2 {
      let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
      let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");
      YandexWaveBridge.SetWaveSettings(mood, btn.value, language);
    } else if row == 3 {
      let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
      let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
      YandexWaveBridge.SetWaveSettings(mood, diversity, btn.value);
    }

    this.Refresh(true);
  }

  public func Refresh(force: Bool) -> Void {
    if this.m_closed {
      return;
    }
    let rev: Uint64 = YandexWaveBridge.GetStateRevision();
    if !force && this.m_hasRevision && rev == this.m_lastRevision {
      return;
    }
    this.m_hasRevision = true;
    this.m_lastRevision = rev;

    let title: String = YandexWaveBridge.GetTrackTitle();
    let artist: String = YandexWaveBridge.GetTrackArtist();
    let status: Int32 = YandexWaveBridge.GetStatusCode();
    let errMsg: String = YandexWaveBridge.GetErrorMessage();
    let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
    let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
    let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");

    if IsDefined(this.m_statusText) {
      this.m_statusText.SetText(this.ShortStatusLabel(status));
      this.m_statusText.SetTintColor(this.StatusColor(status));
    }

    if IsDefined(this.m_trackTitle) {
      if StrLen(title) > 0 {
        this.m_trackTitle.SetText(title);
      } else {
        this.m_trackTitle.SetText(status == 0 ? "Моя волна" : YandexWaveLabels.StatusLabel(status));
      }
    }

    if IsDefined(this.m_trackArtist) {
      if StrLen(artist) > 0 {
        this.m_trackArtist.SetText(artist);
      } else if StrLen(title) > 0 {
        this.m_trackArtist.SetText("Моя волна");
      } else {
        this.m_trackArtist.SetText("");
      }
    }

    if IsDefined(this.m_infoText) {
      let isError: Bool = status == 2 || status == 3 || status == 4;
      if isError {
        let detail: String = StrLen(errMsg) > 0 ? errMsg : YandexWaveLabels.StatusLabel(status);
        this.m_infoText.SetText(detail);
        this.m_infoText.SetTintColor(new HDRColor(0.95, 0.34, 0.34, 1.0));
      } else {
        let summary: String = YandexWaveLabels.MoodLabel(mood)
          + "  •  " + YandexWaveLabels.DiversityLabel(diversity)
          + "  •  " + YandexWaveLabels.LanguageLabel(language);
        this.m_infoText.SetText(summary);
        this.m_infoText.SetTintColor(new HDRColor(0.58, 0.68, 0.78, 0.92));
      }
    }

    this.UpdateVisuals();
  }

  private func UpdateVisuals() -> Void {
    if IsDefined(this.m_outerBorder) {
      this.m_outerBorder.SetColor(this.m_focused
        ? new HDRColor(0.95, 0.24, 0.29, 0.95)
        : new HDRColor(0.37, 0.96, 1.0, 0.42));
      this.m_outerBorder.SetThickness(this.m_focused ? 3.0 : 2.0);
    }

    if IsDefined(this.m_focusBadge) {
      this.m_focusBadge.SetText(this.m_focused ? "ФОКУС" : "");
    }

    if IsDefined(this.m_hintText) {
      this.m_hintText.SetText(this.m_focused
        ? "[←/→/↑/↓] Выбор   [Enter/F] Нажать   [Esc/Tab] К списку"
        : "[→ / Tab] Настроить волну   •   Клик по кнопкам");
      this.m_hintText.SetTintColor(this.m_focused
        ? new HDRColor(0.95, 0.42, 0.46, 0.95)
        : new HDRColor(0.68, 0.76, 0.85, 0.90));
    }

    let liked: Bool = YandexWaveBridge.IsLiked();
    let disliked: Bool = YandexWaveBridge.IsDisliked();
    let mood: String = this.NonEmpty(YandexWaveBridge.GetMoodEnergy(), "all");
    let diversity: String = this.NonEmpty(YandexWaveBridge.GetDiversity(), "default");
    let language: String = this.NonEmpty(YandexWaveBridge.GetLanguage(), "any");

    for btn in this.m_buttons {
      let isCursor: Bool = this.m_focused && btn.row == this.m_focusRow && btn.col == this.m_focusCol;
      let isHover: Bool = btn.row == this.m_hoverRow && btn.col == this.m_hoverCol;
      let isSelected: Bool = false;
      let isLikeBtn: Bool = btn.row == 0 && btn.col == 0 && liked;
      let isDislikeBtn: Bool = btn.row == 0 && btn.col == 1 && disliked;

      if btn.row == 1 {
        isSelected = Equals(btn.value, mood);
      } else if btn.row == 2 {
        isSelected = Equals(btn.value, diversity);
      } else if btn.row == 3 {
        isSelected = Equals(btn.value, language);
      }

      let fillColor: HDRColor = new HDRColor(0.09, 0.11, 0.16, 0.90);
      let borderColor: HDRColor = new HDRColor(0.24, 0.30, 0.40, 0.75);
      let textColor: HDRColor = new HDRColor(0.84, 0.88, 0.94, 0.95);
      let thickness: Float = 1.5;

      if isSelected {
        fillColor = new HDRColor(0.08, 0.24, 0.29, 0.92);
        borderColor = new HDRColor(0.37, 0.96, 1.0, 0.85);
        textColor = new HDRColor(0.37, 0.96, 1.0, 1.0);
        thickness = 2.0;
      }

      if isLikeBtn {
        fillColor = new HDRColor(0.24, 0.19, 0.05, 0.92);
        borderColor = new HDRColor(1.0, 0.85, 0.25, 1.0);
        textColor = new HDRColor(1.0, 0.85, 0.25, 1.0);
        thickness = 2.0;
      } else if isDislikeBtn {
        fillColor = new HDRColor(0.25, 0.07, 0.09, 0.92);
        borderColor = new HDRColor(0.95, 0.24, 0.29, 0.95);
        textColor = new HDRColor(0.95, 0.36, 0.40, 1.0);
        thickness = 2.0;
      }

      if isHover {
        fillColor = new HDRColor(
          MinF(fillColor.Red + 0.06, 1.0),
          MinF(fillColor.Green + 0.07, 1.0),
          MinF(fillColor.Blue + 0.09, 1.0),
          0.96
        );
        if !isSelected && !isLikeBtn && !isDislikeBtn {
          borderColor = new HDRColor(0.60, 0.75, 0.88, 0.90);
        }
      }

      if isCursor {
        borderColor = new HDRColor(0.95, 0.24, 0.29, 0.98);
        thickness = 3.0;
        if !isSelected && !isLikeBtn && !isDislikeBtn {
          fillColor = new HDRColor(0.18, 0.10, 0.14, 0.95);
          textColor = new HDRColor(1.0, 0.95, 0.95, 1.0);
        }
      }

      if IsDefined(btn.bg) {
        btn.bg.SetTintColor(fillColor);
      }
      if IsDefined(btn.border) {
        btn.border.SetColor(borderColor);
        btn.border.SetThickness(thickness);
      }
      if IsDefined(btn.label) {
        btn.label.SetTintColor(textColor);
      }
    }
  }

  private func MakeText(name: CName, content: String, size: Int32, style: CName, color: HDRColor) -> ref<inkText> {
    let t: ref<inkText> = new inkText();
    t.SetName(name);
    t.SetFitToContent(false);
    t.SetFontFamily("base\\gameplay\\gui\\fonts\\raj\\raj.inkfontfamily");
    t.SetFontStyle(style);
    t.SetFontSize(size);
    t.SetTintColor(color);
    t.SetText(content);
    return t;
  }

  private func MakeRow(parent: ref<inkVerticalPanel>, name: CName, topMargin: Float) -> ref<inkHorizontalPanel> {
    let row: ref<inkHorizontalPanel> = new inkHorizontalPanel();
    row.SetName(name);
    row.SetFitToContent(true);
    row.SetMargin(new inkMargin(0.0, topMargin, 0.0, 0.0));
    row.Reparent(parent);
    return row;
  }

  private func AddSectionLabel(parent: ref<inkVerticalPanel>, text: String, topMargin: Float) -> Void {
    let label: ref<inkText> = this.MakeText(n"ywSection", text, 16, n"Semi-Bold", new HDRColor(0.37, 0.96, 1.0, 0.78));
    label.SetSize(new Vector2(480.0, 22.0));
    label.SetMargin(new inkMargin(0.0, topMargin, 0.0, 0.0));
    label.SetHorizontalAlignment(textHorizontalAlignment.Left);
    label.SetVerticalAlignment(textVerticalAlignment.Center);
    label.Reparent(parent);
  }

  private func AddDivider(parent: ref<inkVerticalPanel>, topMargin: Float, bottomMargin: Float, color: HDRColor) -> Void {
    let line: ref<inkRectangle> = new inkRectangle();
    line.SetName(n"ywDivider");
    line.SetSize(new Vector2(480.0, 2.0));
    line.SetMargin(new inkMargin(0.0, topMargin, 0.0, bottomMargin));
    line.SetTintColor(color);
    line.Reparent(parent);
  }

  private func AddButton(parent: ref<inkHorizontalPanel>, row: Int32, col: Int32, text: String, value: String, width: Float, height: Float, fontSize: Int32, leftMargin: Float) -> Void {
    let box: ref<inkCanvas> = new inkCanvas();
    box.SetName(StringToName(s"ywBtn_\(row)_\(col)"));
    box.SetSize(new Vector2(width, height));
    box.SetMargin(new inkMargin(leftMargin, 0.0, 0.0, 0.0));
    box.SetInteractive(true);
    box.Reparent(parent);

    let bg: ref<inkRectangle> = new inkRectangle();
    bg.SetName(n"bg");
    bg.SetAnchor(inkEAnchor.Fill);
    bg.Reparent(box);

    let border: ref<YandexWaveBorder> = new YandexWaveBorder();
    border.Build(box, width, height, 1.5, new HDRColor(0.24, 0.30, 0.40, 0.75));

    let label: ref<inkText> = this.MakeText(n"label", text, fontSize, n"Medium", new HDRColor(0.90, 0.94, 0.98, 1.0));
    label.SetAnchor(inkEAnchor.Fill);
    label.SetMargin(new inkMargin(6.0, 0.0, 6.0, 0.0));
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

  private func RowLength(row: Int32) -> Int32 {
    switch row {
      case 0: return 3;
      case 1: return 5;
      case 2: return 4;
      case 3: return 3;
    }
    return 1;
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
      case 0: return new HDRColor(0.37, 0.96, 1.0, 0.95);
      case 1: return new HDRColor(1.0, 0.85, 0.25, 0.95);
      case 2:
      case 3:
      case 4: return new HDRColor(0.95, 0.30, 0.32, 0.98);
      case 5: return new HDRColor(0.68, 0.74, 0.82, 0.90);
    }
    return new HDRColor(0.37, 0.96, 1.0, 0.95);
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

  private func PlayNavSound() -> Void {
    if IsDefined(this.m_owner) {
      this.m_owner.PlaySound(n"Holocall", n"Navigation");
    }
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

  let player: ref<GameObject> = this.GetPlayerControlledObject();
  if IsDefined(player) {
    player.RegisterInputListener(this, n"popup_moveLeft");
    player.RegisterInputListener(this, n"popup_moveRight");
    player.RegisterInputListener(this, n"popup_goto");
  }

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
    if !this.m_yandexWaveSelected && IsDefined(this.m_yandexWavePanel) {
      this.m_yandexWavePanel.ExitPanelFocus();
    }
    this.UpdateYandexWaveVisibility();
  }
}

@wrapMethod(VehicleRadioPopupGameController)
public func RadioXLShowTab(next: Int32, dir: Int32) -> Void {
  wrappedMethod(next, dir);
  if next != 0 && IsDefined(this.m_yandexWavePanel) {
    this.m_yandexWavePanel.ExitPanelFocus();
  }
  this.UpdateYandexWaveVisibility();
}

@wrapMethod(VehicleRadioPopupGameController)
protected cb func OnAction(action: ListenerAction, consumer: ListenerActionConsumer) -> Bool {
  if IsDefined(this.m_yandexWavePanel) {
    if this.RadioXLTabShown() != 0 {
      if this.m_yandexWavePanel.IsShown() || this.m_yandexWavePanel.IsFocused() {
        this.m_yandexWavePanel.SetPanelVisible(false);
      }
      return wrappedMethod(action, consumer);
    }
    if this.m_yandexWavePanel.HandleAction(action) {
      return true;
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

@addMethod(VehicleRadioPopupGameController)
protected cb func OnUninitialize() -> Bool {
  if IsDefined(this.m_yandexWavePanel) {
    this.m_yandexWavePanel.Shutdown();
  }
  return true;
}
