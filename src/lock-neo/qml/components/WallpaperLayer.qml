// Copyright (C) 2026 GXDE Project
//
// One still/video lock-screen background layer. Video frames are rendered by
// LockVideoItem from the process-wide shared decoder; destroying this layer
// releases only the presentation view, never a dedicated decoder.

import QtQuick
import QtQuick.Effects

Item {
  id: backgroundLayer
  objectName: "wallpaperLayer"

  anchors.fill: parent
  clip: true

  property string source: ""
  property bool isVideo: false
  property string fallbackSource: ""
  property bool active: false
  property real blurAmount: 0
  property int displayMethod: 0
  property rect screenRect: Qt.rect(0, 0, width, height)
  property rect unionRect: screenRect

  readonly property bool usingFallback: _usingFallback
  readonly property bool showingVideo: isVideo && !_usingFallback
  readonly property bool spanning: displayMethod === 4
    && screenRect.width > 0 && unionRect.width > 0

  property bool _videoMode: false
  property bool _usingFallback: false
  property bool _videoVisible: false
  property bool _gotFrame: false
  property bool _gaveUp: false
  property bool _readyEmitted: false
  property string _failure: ""

  signal ready()
  signal failed(string reason)

  opacity: 0

  function loadMedia(uri, video, fallback) {
    source = uri
    isVideo = video
    fallbackSource = fallback || ""
    _videoMode = video
    _usingFallback = false
    _videoVisible = false
    _gotFrame = false
    _gaveUp = false
    _readyEmitted = false
    _failure = ""
    if (video && active)
      videoTimeout.restart()
  }

  function setActive(value) {
    active = value
    if (_videoMode && !_usingFallback) {
      if (value && !_gotFrame)
        videoTimeout.restart()
      else if (!value)
        videoTimeout.stop()
    }
  }

  function markReady() {
    videoTimeout.stop()
    if (!_readyEmitted) {
      _readyEmitted = true
      ready()
    }
  }

  function mediaFailed(message) {
    videoTimeout.stop()
    if (_usingFallback || _gaveUp) {
      _failure = message
      _gaveUp = true
      failed(_failure)
      return
    }
    if (!source)
      return

    _usingFallback = true
    _videoVisible = false
    _failure = message
    if (!fallbackSource) {
      _gaveUp = true
      failed(message)
      return
    }
    // The image's onStatusChanged emits ready once the static fallback is
    // paintable, so callers never fade to an empty layer.
  }

  Image {
    id: image
    objectName: "wallpaperImage"

    x: backgroundLayer.spanning
      ? backgroundLayer.unionRect.x - backgroundLayer.screenRect.x : 0
    y: backgroundLayer.spanning
      ? backgroundLayer.unionRect.y - backgroundLayer.screenRect.y : 0
    width: backgroundLayer.spanning
      ? backgroundLayer.unionRect.width : backgroundLayer.width
    height: backgroundLayer.spanning
      ? backgroundLayer.unionRect.height : backgroundLayer.height
    source: backgroundLayer._videoMode && !backgroundLayer._usingFallback
      ? "" : (backgroundLayer._usingFallback
        ? backgroundLayer.fallbackSource : backgroundLayer.source)
    fillMode: backgroundLayer.displayMethod === 1 ? Image.Stretch
      : backgroundLayer.displayMethod === 2 ? Image.PreserveAspectFit
      : backgroundLayer.displayMethod === 3 ? Image.Pad
      : Image.PreserveAspectCrop
    horizontalAlignment: Image.AlignHCenter
    verticalAlignment: Image.AlignVCenter
    asynchronous: true
    cache: false
    smooth: true
    mipmap: true
    layer.enabled: !backgroundLayer.showingVideo
      && backgroundLayer.blurAmount > 0.001
    layer.smooth: true
    layer.effect: MultiEffect {
      objectName: "wallpaperEffect"
      blurEnabled: true
      blurMax: 32
      blur: backgroundLayer.blurAmount
      autoPaddingEnabled: false
      brightness: -0.05 * backgroundLayer.blurAmount
      contrast: 0.02
    }

    onStatusChanged: {
      if (status === Image.Ready) {
        backgroundLayer.markReady()
      } else if (status === Image.Error) {
        if (!backgroundLayer._videoMode || backgroundLayer._usingFallback)
          backgroundLayer.failed(backgroundLayer._usingFallback
            ? "The static fallback wallpaper could not be loaded"
            : "The image wallpaper could not be loaded")
      }
    }
  }

  LockVideoItem {
    id: videoItem
    objectName: "wallpaperVideoItem"

    anchors.fill: parent
    source: backgroundLayer._videoMode && !backgroundLayer._usingFallback
      ? backgroundLayer.source : ""
    active: backgroundLayer.active && backgroundLayer._videoMode
      && !backgroundLayer._usingFallback
    visible: backgroundLayer._videoMode && !backgroundLayer._usingFallback
      && backgroundLayer._videoVisible
    displayMethod: backgroundLayer.displayMethod
    screenRect: backgroundLayer.screenRect
    unionRect: backgroundLayer.unionRect

    onFirstFrameReady: {
      if (!backgroundLayer._videoMode || backgroundLayer._usingFallback)
        return
      backgroundLayer._gotFrame = true
      backgroundLayer._videoVisible = true
      backgroundLayer.markReady()
    }
    onFailed: function(message) {
      if (backgroundLayer._videoMode && !backgroundLayer._usingFallback)
        backgroundLayer.mediaFailed(message)
    }
  }

  Timer {
    id: videoTimeout
    interval: 8000
    repeat: false
    onTriggered: {
      if (backgroundLayer._videoMode && !backgroundLayer._gotFrame
          && !backgroundLayer._usingFallback) {
        backgroundLayer.mediaFailed(
          "Timed out while loading the video wallpaper")
      }
    }
  }
}
