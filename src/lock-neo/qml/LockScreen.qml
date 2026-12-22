// Copyright (C) 2026 CharOfString <root@charofstring.cc>
//
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the Free
// Software Foundation, version 3.
//
// This program is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
// more details.
//
// You should have received a copy of the GNU General Public License along with
// this program. If not, see <https://www.gnu.org/licenses/>.

import QtQuick

Item {
  id: screen

  property var backend: null
  property bool primaryScreen: true
  property bool virtualKeyboardAvailable: false
  property bool testMode: false
  property bool windowVisible: true
  property rect screenGeometry: Qt.rect(0, 0, width, height)
  property rect unionGeometry: screenGeometry
  readonly property int displayMethod:
    backend ? backend.wallpaperDisplayMethod : 0
  readonly property bool ready: backend !== null

  // Lock anim: the wallpaper fades in sharp. It blurs only behind the password
  // card, following the clock <-> password stage transition both ways.
  property real revealProgress: 0
  readonly property real wallpaperBlurMax: 1.0
  readonly property real clockStageDim: {
    const luma = (screen.backend && screen.backend.backgroundLuminance) || 0
    return luma > 0.5 ? 1 - 0.5 / luma : 0
  }
  property real clockStageDimShown: clockStageDim
  Behavior on clockStageDimShown {
    enabled: screen.windowVisible
    NumberAnimation { duration: 300; easing.type: Easing.OutCubic }
  }
  property bool unlocking: false
  readonly property bool mediaActive: windowVisible && !unlocking
  readonly property bool mediaPlaybackAllowed:
    !backend || backend.mediaPlaybackAllowed
  readonly property string backendBackgroundUri:
    backend ? (backend.backgroundUri || "") : ""
  readonly property bool backendBackgroundIsVideo:
    backend ? !!backend.backgroundIsVideo : false
  readonly property string backendBackgroundFallbackUri:
    backend ? (backend.backgroundFallbackUri || "") : ""

  // Two media layers are enough for a cross-fade. The incoming layer is
  // requested first and only fades in after its first paint/frame is ready.
  property int _currentMediaSlot: -1
  property int _incomingMediaSlot: -1
  property string _mediaKey: ""
  property string _incomingMediaKey: ""
  property string _incomingUri: ""
  property string _incomingFallback: ""
  property bool _incomingIsVideo: false
  property bool _crossfading: false
  property bool _hasPendingMedia: false

  // Start on the clock stage, like the login screen: full-screen wallpaper
  // with the time and date in the middle. One click/key press opens the
  // password card directly (no avatar selection step).
  property bool passwordStage: false
  property real loginProgress: passwordStage ? 1.0 : 0.0
  property bool mediaCardRequested: false
  property bool keyboardRequested: false
  readonly property real keyboardInset: keyboardPanel.visible
    ? (keyboardPanel.height + keyboardPanel.screenMargin) * keyboardPanel.slide
    : 0

  Behavior on loginProgress {
    enabled: screen.windowVisible
    NumberAnimation {
      duration: 180
      easing.type: Easing.Linear
    }
  }

  function stageEase(start, end) {
    const t = Math.max(0, Math.min(1,
      (screen.loginProgress - start) / (end - start)))
    return 1 - Math.pow(1 - t, 3)
  }

  readonly property real clockProgress: stageEase(0.0, 1.0)
  readonly property real pillProgress: stageEase(0.0, 0.25)
  readonly property real cardProgress: stageEase(0.05, 1.0)
  readonly property real controlsProgress: stageEase(0.1, 1.0)

  // Listening starts with the lock (LockWorker). After pam_fprintd used up its
  // tries, the next deliberate stage change re-arms it.
  function rearmFingerprint() {
    if (screen.backend && screen.backend.StartFingerprint)
      screen.backend.StartFingerprint()
  }

  function enterPasswordStage() {
    if (!screen.primaryScreen || screen.unlocking) return
    if (!screen.passwordStage) screen.rearmFingerprint()
    screen.passwordStage = true
    screen.forceActiveFocus()
    loginCard.focusPassword()
  }

  function leavePasswordStage() {
    if (!screen.passwordStage) return
    if (screen.backend && screen.backend.authenticating) return
    if (screen.backend && screen.backend.pendingPowerAction.length > 0) {
      screen.backend.CancelPowerAction()
    }
    screen.passwordStage = false
    screen.mediaCardRequested = false
    screen.keyboardRequested = false
    loginCard.clearPassword()
    screen.forceActiveFocus()
    screen.rearmFingerprint()
  }

  function closePopups() {
    let closed = false
    if (userSwitcher.opened) { userSwitcher.close(); closed = true }
    if (powerMenu.opened) { powerMenu.close(); closed = true }
    if (screen.mediaCardRequested) {
      screen.mediaCardRequested = false
      closed = true
    }
    return closed
  }

  signal requestQuit()
  signal unlockFadeFinished()

  function startReveal() {
    if (!screen.windowVisible || screen._currentMediaSlot < 0) return
    // DPR reloads report Ready again; do not fade an already shown wallpaper
    // back in from black.
    if (revealAnimation.running || screen.revealProgress >= 1) return
    revealAnimation.restart()
  }

  function mediaKeyForBackend() {
    if (!screen.ready || !screen.backend) return ""
    const uri = screen.backend.backgroundUri || ""
    if (!uri.length) return ""
    return uri + "|" + (screen.backend.backgroundIsVideo ? "video" : "image")
      + "|" + (screen.backend.backgroundFallbackUri || "")
  }

  function loaderForSlot(slot) {
    return slot === 0 ? wallpaperLoaderA : wallpaperLoaderB
  }

  function syncMediaActivity() {
    const shouldPlay = screen.mediaActive && screen.mediaPlaybackAllowed
    const a = wallpaperLoaderA.item
    const b = wallpaperLoaderB.item
    if (a) a.setActive(shouldPlay)
    if (b) b.setActive(shouldPlay)
  }

  function teardownMedia() {
    revealAnimation.stop()
    crossfadeAnimation.stop()
    if (wallpaperLoaderA.item) wallpaperLoaderA.item.setActive(false)
    if (wallpaperLoaderB.item) wallpaperLoaderB.item.setActive(false)
    wallpaperLoaderA.active = false
    wallpaperLoaderB.active = false
    _currentMediaSlot = -1
    _incomingMediaSlot = -1
    _mediaKey = ""
    _incomingMediaKey = ""
    _crossfading = false
    _hasPendingMedia = false
  }

  function loadIncomingMedia(slot, uri, isVideo, fallback, key) {
    const loader = loaderForSlot(slot)
    _incomingMediaSlot = slot
    _incomingMediaKey = key
    _incomingUri = uri
    _incomingIsVideo = isVideo
    _incomingFallback = fallback
    loader.active = false
    loader.active = true
  }

  function mediaLoaderLoaded(slot) {
    if (slot !== screen._incomingMediaSlot) return
    const loader = loaderForSlot(slot)
    const layer = loader.item
    if (!layer) return
    layer.blurAmount = Qt.binding(function() {
      return screen.wallpaperBlurMax * screen.clockProgress
    })
    layer.displayMethod = Qt.binding(function() {
      return screen.displayMethod
    })
    layer.screenRect = Qt.binding(function() {
      return screen.screenGeometry
    })
    layer.unionRect = Qt.binding(function() {
      return screen.unionGeometry
    })
    layer.loadMedia(screen._incomingUri, screen._incomingIsVideo,
      screen._incomingFallback)
    layer.setActive(screen.mediaActive && screen.mediaPlaybackAllowed)
  }

  function refreshMedia() {
    if (!screen.windowVisible || !screen.ready) return
    if (!screen.mediaPlaybackAllowed) return
    const key = mediaKeyForBackend()
    if (!key.length) {
      if (screen._currentMediaSlot >= 0 || screen._incomingMediaSlot >= 0)
        teardownMedia()
      return
    }
    if (key === screen._mediaKey && screen._currentMediaSlot >= 0) {
      syncMediaActivity()
      return
    }
    if (screen._crossfading || screen._incomingMediaSlot >= 0) {
      _hasPendingMedia = true
      return
    }

    const slot = screen._currentMediaSlot === 0 ? 1 : 0
    loadIncomingMedia(slot, screen.backend.backgroundUri,
      !!screen.backend.backgroundIsVideo,
      screen.backend.backgroundFallbackUri || "", key)
  }

  function mediaLayerReady(slot) {
    if (slot !== screen._incomingMediaSlot || !screen.windowVisible
        || !screen.mediaPlaybackAllowed)
      return
    const incoming = loaderForSlot(slot).item
    if (!incoming) return

    if (screen._currentMediaSlot < 0) {
      _currentMediaSlot = slot
      _incomingMediaSlot = -1
      _mediaKey = _incomingMediaKey
      _incomingMediaKey = ""
      incoming.opacity = 1
      startReveal()
      if (_hasPendingMedia) {
        _hasPendingMedia = false
        refreshMedia()
      }
      return
    }

    const outgoing = loaderForSlot(screen._currentMediaSlot).item
    if (!outgoing) {
      screen._currentMediaSlot = slot
      screen._incomingMediaSlot = -1
      screen._mediaKey = screen._incomingMediaKey
      screen._incomingMediaKey = ""
      incoming.opacity = 1
      return
    }

    crossfadeAnimation.stop()
    incoming.opacity = 0
    outgoing.opacity = 1
    incomingFade.target = incoming
    outgoingFade.target = outgoing
    screen._crossfading = true
    crossfadeAnimation.restart()
  }

  function finishCrossfade() {
    const outgoingSlot = screen._currentMediaSlot
    const incomingSlot = screen._incomingMediaSlot
    if (incomingSlot < 0) {
      screen._crossfading = false
      return
    }

    screen._currentMediaSlot = incomingSlot
    screen._incomingMediaSlot = -1
    screen._mediaKey = screen._incomingMediaKey
    screen._incomingMediaKey = ""
    screen._crossfading = false
    const outgoing = loaderForSlot(outgoingSlot)
    if (outgoing.item) outgoing.item.setActive(false)
    outgoing.active = false
    const incoming = loaderForSlot(incomingSlot).item
    if (incoming) incoming.opacity = 1

    if (screen._hasPendingMedia) {
      screen._hasPendingMedia = false
      screen.refreshMedia()
    }
  }

  function mediaLayerFailed(slot, message) {
    console.warn("Lock wallpaper failed:", message)
    if (slot !== screen._incomingMediaSlot) return
    const retry = screen._hasPendingMedia
    screen._incomingMediaSlot = -1
    screen._incomingMediaKey = ""
    screen._hasPendingMedia = false
    const loader = loaderForSlot(slot)
    loader.active = false
    if (screen._currentMediaSlot < 0)
      screen.revealProgress = 1
    else if (retry)
      screen.refreshMedia()
  }

  function resetReveal() {
    revealAnimation.stop()
    unlockFadeAnimation.stop()
    screen.revealProgress = 0
    screen.unlocking = false
    screen.opacity = 1
  }

  function cycleLayout() {
    if (!screen.backend) return
    const layouts = screen.backend.kbLayouts
    if (!layouts || layouts.length < 2) return
    const current = layouts.indexOf(screen.backend.currentKbLayout)
    screen.backend.SetKbLayout(layouts[(current + 1) % layouts.length])
  }

  function requestPower(action) {
    if (!screen.backend) return
    screen.backend.RequestPower(action)
    loginCard.focusPassword()
  }

  function handleAuthenticated() {
    loginCard.showSuccess()
    screen.unlocking = true
    unlockFadeAnimation.restart()
  }

  function handleAuthenticationFailed(message) {
    screen.enterPasswordStage()
    loginCard.showError(message)
  }

  function handlePowerActionStarted(action) {
    screen.enterPasswordStage()
    loginCard.showPowerProgress(action)
  }

  function handleShowUserList() {
    if (screen.primaryScreen && screen.backend
        && screen.backend.userSwitchAvailable) {
      screen.enterPasswordStage()
      userSwitcher.open()
    }
  }

  Shortcut {
    sequence: "Escape"
    enabled: !screen.unlocking
    onActivated: {
      if (screen.closePopups()) return
      if (screen.passwordStage) {
        screen.leavePasswordStage()
      } else if (screen.testMode) {
        screen.requestQuit()
      }
    }
  }

  Keys.onPressed: (event) => {
    if (screen.passwordStage || screen.unlocking) return
    screen.enterPasswordStage()
    event.accepted = true
  }

  TapHandler {
    acceptedButtons: Qt.AllButtons
    enabled: !screen.passwordStage && !screen.unlocking
    onTapped: screen.enterPasswordStage()
  }

  onVisibleChanged: {
    if (visible && screen.windowVisible) screen.forceActiveFocus()
  }

  function resetNotifications() {
    if (screen.backend && screen.backend.notifications)
      screen.backend.notifications.Reset()
  }

  onWindowVisibleChanged: {
    if (windowVisible) {
      screen.resetNotifications()
      screen.refreshMedia()
      screen.forceActiveFocus()
    } else {
      screen.resetReveal()
      screen.teardownMedia()
      screen.passwordStage = false
      screen.mediaCardRequested = false
      screen.keyboardRequested = false
      loginCard.clearPassword()
    }
  }

  // main.cc moves the prompt between windows as outputs come and go. The new
  // owner takes keyboard focus; the old one drops back to the clock stage.
  onPrimaryScreenChanged: {
    if (screen.primaryScreen) {
      if (screen.windowVisible) screen.forceActiveFocus()
    } else {
      screen.closePopups()
      screen.passwordStage = false
      screen.keyboardRequested = false
      loginCard.clearPassword()
    }
  }

  Component.onCompleted: {
    screen.resetNotifications()
    screen.refreshMedia()
    if (screen.windowVisible) screen.forceActiveFocus()
  }

  onBackendChanged: {
    if (screen.backend) {
      if (screen._currentMediaSlot >= 0 || screen._incomingMediaSlot >= 0)
        screen.teardownMedia()
      screen.refreshMedia()
    }
  }

  onUnlockingChanged: screen.syncMediaActivity()
  onMediaActiveChanged: screen.syncMediaActivity()
  onMediaPlaybackAllowedChanged: {
    screen.syncMediaActivity()
    screen.refreshMedia()
  }
  onBackendBackgroundUriChanged: screen.refreshMedia()
  onBackendBackgroundIsVideoChanged: screen.refreshMedia()
  onBackendBackgroundFallbackUriChanged: screen.refreshMedia()

  NumberAnimation {
    id: revealAnimation

    target: screen
    property: "revealProgress"
    from: 0
    to: 1
    duration: 700
    easing.type: Easing.OutCubic
  }

  ParallelAnimation {
    id: crossfadeAnimation

    NumberAnimation {
      id: incomingFade
      property: "opacity"
      to: 1
      duration: 420
      easing.type: Easing.InOutCubic
    }

    NumberAnimation {
      id: outgoingFade
      property: "opacity"
      to: 0
      duration: 420
      easing.type: Easing.InOutCubic
    }

    onFinished: screen.finishCrossfade()
  }

  NumberAnimation {
    id: unlockFadeAnimation

    target: screen
    property: "opacity"
    to: 0
    duration: 450
    easing.type: Easing.InOutQuad
    onFinished: screen.unlockFadeFinished()
  }

  // --- Wallpaper -------------------------------------------------------------

  Rectangle {
    anchors.fill: parent
    gradient: Gradient {
      GradientStop { position: 0.0; color: "#18202b" }
      GradientStop { position: 0.55; color: "#10151c" }
      GradientStop { position: 1.0; color: "#07090c" }
    }
  }

  Item {
    id: wallpaperStage
    anchors.fill: parent
    opacity: screen.revealProgress

    Loader {
      id: wallpaperLoaderA
      anchors.fill: parent
      active: false
      onLoaded: screen.mediaLoaderLoaded(0)
      sourceComponent: Component {
        WallpaperLayer { }
      }
    }

    Loader {
      id: wallpaperLoaderB
      anchors.fill: parent
      active: false
      onLoaded: screen.mediaLoaderLoaded(1)
      sourceComponent: Component {
        WallpaperLayer { }
      }
    }
  }

  Connections {
    target: wallpaperLoaderA.item
    function onReady() { screen.mediaLayerReady(0) }
    function onFailed(message) { screen.mediaLayerFailed(0, message) }
  }

  Connections {
    target: wallpaperLoaderB.item
    function onReady() { screen.mediaLayerReady(1) }
    function onFailed(message) { screen.mediaLayerFailed(1, message) }
  }

  Rectangle {
    anchors.fill: parent
    color: "#33000000"
    opacity: screen.clockProgress
    visible: opacity > 0
  }

  Rectangle {
    objectName: "clockStageDim"
    anchors.fill: parent
    color: "black"
    opacity: screen.clockStageDimShown * (1 - screen.clockProgress)
    visible: opacity > 0
  }

  Rectangle {
    anchors.fill: parent
    opacity: 0.5 + 0.5 * screen.clockProgress
    gradient: Gradient {
      GradientStop { position: 0.0; color: "#66000000" }
      GradientStop { position: 0.45; color: "#1f000000" }
      GradientStop { position: 1.0; color: "#a6000000" }
    }
  }

  // --- Clock -----------------------------------------------------------------

  Clock {
    id: clock

    // Same top position as the login screen once its password card is open.
    readonly property real topY: 72
    readonly property real clockStageY: Math.round((parent.height - height) / 2)

    readonly property bool crowded: Math.round((parent.height
      - (keyboardPanel.height + keyboardPanel.screenMargin)
      - loginCard.height) / 2) < topY + height + 12

    anchors.horizontalCenter: parent.horizontalCenter
    y: Math.round(clockStageY + (topY - clockStageY) * screen.clockProgress)
    opacity: crowded && keyboardPanel.visible ? 1 - keyboardPanel.slide : 1
  }

  NotificationPill {
    id: notificationPill

    readonly property bool shown: !!(screen.primaryScreen && screen.backend
      && screen.backend.notifications
      && screen.backend.notifications.available
      && screen.backend.notifications.count > 0)

    anchors.horizontalCenter: parent.horizontalCenter
    anchors.top: clock.bottom
    anchors.topMargin: 20
    count: shown ? screen.backend.notifications.count : 0
    opacity: 1.0 - screen.pillProgress
    visible: shown && opacity > 0
  }

  // Secondary outputs keep the wallpaper and clock but do not duplicate the
  // password prompt.
  ShadowText {
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.top: clock.bottom
    anchors.topMargin: 16
    visible: !screen.primaryScreen
    text: qsTr("Screen locked")
    pixelSize: 18
    weight: Font.Light
    shadowOpacity: 0.22
  }


  // --- Login -----------------------------------------------------------------

  LoginCard {
    id: loginCard
    objectName: "loginCard"

    anchors.centerIn: parent
    anchors.verticalCenterOffset: -Math.round(screen.keyboardInset / 2)
    visible: screen.primaryScreen
      && (screen.passwordStage || screen.cardProgress > 0)
    enabled: screen.passwordStage && screen.backend !== null
    opacity: screen.cardProgress
    scale: 0.97 + 0.03 * screen.cardProgress
    transform: Translate { y: Math.round((1 - screen.cardProgress) * 24) }
    backend: screen.backend
    testMode: screen.testMode
    onRequestQuit: screen.requestQuit()
    onErrorShown: authFailureGlow.flash()
  }

  Text {
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.bottom: parent.bottom
    anchors.bottomMargin: 28
    visible: screen.testMode && screen.primaryScreen && !screen.passwordStage
    text: qsTr("Demo mode: press any key to continue, Esc to quit")
    color: "#99c9d5e8"
    font.pixelSize: 12
    renderType: Text.NativeRendering
  }

  // --- Bottom controls -------------------------------------------------------

  Row {
    id: controls

    readonly property real revealProgress: screen.controlsProgress
    readonly property real bottomMargin: 12
    readonly property real hiddenY: parent.height - height / 2
    readonly property real shownY: parent.height - height - bottomMargin

    anchors.right: parent.right
    anchors.rightMargin: 12
    y: hiddenY + (shownY - hiddenY) * revealProgress - screen.keyboardInset
    opacity: revealProgress
    spacing: 12
    visible: screen.primaryScreen && screen.ready
      && (screen.passwordStage || revealProgress > 0)

    IconButton {
      visible: screen.backend && screen.backend.kbLayouts
        && screen.backend.kbLayouts.length > 1
      label: screen.backend && screen.backend.currentKbLayout
        ? screen.backend.currentKbLayout.toUpperCase() : ""
      accessibleName: qsTr("Keyboard layout")
      onClicked: screen.cycleLayout()
    }

    IconButton {
      visible: screen.backend && screen.backend.userSwitchAvailable
      source: "qrc:/lock/icons/user-switch.svg"
      accessibleName: qsTr("Switch user")
      onClicked: {
        screen.closePopups()
        userSwitcher.open()
      }
    }

    IconButton {
      id: volumeButton

      objectName: "volumeButton"
      readonly property var audio: (screen.backend && screen.backend.audio)
        || null

      visible: mediaIndicator.hasAudio || mediaIndicator.hasMedia
      source: mediaIndicator.volumeIcon(audio)
      padding: 7
      iconSize: 18
      accessibleName: qsTr("Volume")
      onClicked: {
        const wasOpen = screen.mediaCardRequested
        screen.closePopups()
        screen.mediaCardRequested = !wasOpen
        if (!wasOpen) mediaIndicator.tapped = true
      }

      WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: (event) => {
          const audio = volumeButton.audio
          if (!audio || event.angleDelta.y === 0) return
          const base = audio.muted ? 0 : audio.volume
          audio.SetVolume(base + (event.angleDelta.y > 0 ? 0.05 : -0.05))
        }
      }
    }

    IconButton {
      visible: screen.virtualKeyboardAvailable
      source: "qrc:/icons/keyboard.svg"
      accessibleName: qsTr("Virtual keyboard")
      onClicked: screen.keyboardRequested = !screen.keyboardRequested
    }

    IconButton {
      source: "qrc:/icons/power.svg"
      accessibleName: qsTr("Power")
      onClicked: {
        const wasOpen = powerMenu.opened
        screen.closePopups()
        if (!wasOpen) powerMenu.open()
      }
    }
  }

  MediaIndicator {
    id: mediaIndicator

    readonly property bool shown: screen.primaryScreen
      && !screen.keyboardRequested
      && (screen.passwordStage
            ? screen.mediaCardRequested && (hasMedia || hasAudio)
            : hasMedia)

    objectName: "mediaCard"
    anchors.right: parent.right
    anchors.rightMargin: 12
    anchors.bottom: parent.bottom
    anchors.bottomMargin: 12 + 32 + 16
    media: (screen.backend && screen.backend.media) || null
    audio: (screen.backend && screen.backend.audio) || null
    opacity: shown ? 1.0 : 0.0
    visible: opacity > 0
    onShownChanged: if (!shown) collapse()

    Behavior on opacity {
      NumberAnimation {
        duration: 140
        easing.type: Easing.OutCubic
      }
    }
  }

  UserSwitcher {
    id: userSwitcher
    backend: screen.backend
  }

  PowerMenu {
    id: powerMenu
    backend: screen.backend
    onTriggered: function(action) { screen.requestPower(action) }
  }

  Item {
    id: keyboardPanel

    readonly property real screenMargin: 12
    readonly property real padding: 8
    readonly property bool open: screen.keyboardRequested
      && screen.passwordStage && keyboardLoader.status === Loader.Ready
    property real slide: open ? 1 : 0

    objectName: "keyboardPanel"
    width: Math.min(parent.width - 2 * screenMargin, 960)
    height: (keyboardLoader.item ? keyboardLoader.item.height : 0)
      + 2 * padding
    x: Math.round((parent.width - width) / 2)
    y: Math.round(parent.height - (height + screenMargin) * slide)
    visible: screen.primaryScreen && slide > 0

    Behavior on slide {
      enabled: screen.windowVisible
      NumberAnimation {
        duration: keyboardPanel.open ? 220 : 180
        easing.type: keyboardPanel.open ? Easing.OutCubic : Easing.InCubic
      }
    }

    Rectangle {
      anchors.fill: parent
      radius: 8
      color: "#b8121720"
      border.width: 1
      border.color: "#2effffff"
    }

    Loader {
      id: keyboardLoader

      x: keyboardPanel.padding
      y: keyboardPanel.padding
      width: keyboardPanel.width - 2 * keyboardPanel.padding
      active: false
      asynchronous: true

      sourceComponent: Component {
        VirtualKeyboardPanel { }
      }

      onLoaded: {
        if (item) {
          item.width = Qt.binding(function() { return keyboardLoader.width })
        }
      }
    }

    Connections {
      target: screen
      function onKeyboardRequestedChanged() {
        if (screen.keyboardRequested) keyboardLoader.active = true
      }
    }
  }

  Item {
    id: authFailureGlow

    readonly property color glowColor: "#be543c"
    readonly property real glowSize: Math.min(width, height) * 0.14

    function flash() {
      flashAnimation.restart()
    }

    objectName: "authFailureGlow"
    anchors.fill: parent
    z: 100
    opacity: 0
    visible: opacity > 0

    SequentialAnimation {
      id: flashAnimation

      NumberAnimation {
        target: authFailureGlow
        property: "opacity"
        to: 1.0
        duration: 160
        easing.type: Easing.OutCubic
      }
      PauseAnimation {
        duration: 700
      }
      NumberAnimation {
        target: authFailureGlow
        property: "opacity"
        to: 0.0
        duration: 900
        easing.type: Easing.InOutQuad
      }
    }

    component EdgeGlow: Rectangle {
      required property real edgeRotation
      rotation: edgeRotation
      gradient: Gradient {
        GradientStop {
          position: 0.0
          color: Qt.rgba(authFailureGlow.glowColor.r,
            authFailureGlow.glowColor.g, authFailureGlow.glowColor.b, 0.6)
        }
        GradientStop {
          position: 0.35
          color: Qt.rgba(authFailureGlow.glowColor.r,
            authFailureGlow.glowColor.g, authFailureGlow.glowColor.b, 0.22)
        }
        GradientStop {
          position: 1.0
          color: Qt.rgba(authFailureGlow.glowColor.r,
            authFailureGlow.glowColor.g, authFailureGlow.glowColor.b, 0.0)
        }
      }
    }

    EdgeGlow {
      edgeRotation: 0
      x: 0
      y: 0
      width: parent.width
      height: parent.glowSize
    }

    EdgeGlow {
      edgeRotation: 180
      x: 0
      y: parent.height - height
      width: parent.width
      height: parent.glowSize
    }

    EdgeGlow {
      edgeRotation: -90
      x: (parent.glowSize - parent.height) / 2
      y: (parent.height - parent.glowSize) / 2
      width: parent.height
      height: parent.glowSize
    }

    EdgeGlow {
      edgeRotation: 90
      x: parent.width - (parent.glowSize + parent.height) / 2
      y: (parent.height - parent.glowSize) / 2
      width: parent.height
      height: parent.glowSize
    }
  }
}
