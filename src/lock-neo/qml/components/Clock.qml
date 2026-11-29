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

// The clock and date deliberately mirror Greeter/MainWindow.qml so the lock
// screen looks like the login screen with its password card open.
Item {
  id: clock

  property date now: new Date()
  readonly property real timeInkTop: time.inkTop
  readonly property real timeInkHeight: time.inkHeight

  implicitWidth: Math.max(time.width, date.width)
  implicitHeight: date.y + date.height
  width: implicitWidth
  height: implicitHeight

  Timer {
    interval: 1000
    running: true
    repeat: true
    triggeredOnStart: true
    onTriggered: clock.now = new Date()
  }

  ShadowText {
    id: time

    anchors.horizontalCenter: parent.horizontalCenter
    y: -inkTop
    text: Qt.formatTime(clock.now, "hh:mm")
    pixelSize: 48
    weight: Font.Black
    shadowOpacity: 0.24
  }

  ShadowText {
    id: date

    anchors.horizontalCenter: parent.horizontalCenter
    y: time.inkHeight + 8 - inkTop
    text: Qt.locale().toString(clock.now, Locale.LongFormat)
    pixelSize: 16
    weight: Font.Light
    shadowOpacity: 0.22
  }
}
