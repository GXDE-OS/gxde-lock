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
import QtQuick.Controls.Basic

Item {
  id: card

  property var backend: null
  property bool testMode: false
  property string errorText: ""
  property string statusText: ""
  readonly property color warningColor: "#be543c"
  readonly property bool warning: errorText.length > 0
    || !!(backend && backend.lockedOut)
  readonly property bool fingerprintListening:
    !!(backend && backend.fingerprintListening)

  // The last rejection already shook the card; say why the reader stopped.
  Connections {
    target: card.backend
    ignoreUnknownSignals: true
    function onFingerprintChanged() {
      if (card.backend.fingerprintGaveUp)
        card.errorText = qsTr("Fingerprint did not match too many times. Enter your password.")
    }
  }

  signal requestQuit()
  signal errorShown()

  // Matches Greeter/PasswordCard.qml: 300 px card, 16 px padding.
  implicitWidth: 300
  implicitHeight: content.implicitHeight + 20 + 16
  width: Math.max(260, Math.min(implicitWidth,
    parent ? parent.width - 64 : implicitWidth))
  height: implicitHeight
  enabled: backend !== null

  transform: Translate { id: shakeTranslate }

  function powerLabel(action) {
    switch (action) {
    case "shutdown": return qsTr("Shut Down")
    case "reboot": return qsTr("Restart")
    case "suspend": return qsTr("Suspend")
    case "hibernate": return qsTr("Hibernate")
    default: return action
    }
  }

  // Whole sentences per action: word order differs between languages.
  function powerProgress(action) {
    switch (action) {
    case "shutdown": return qsTr("Shutting down…")
    case "reboot": return qsTr("Restarting…")
    case "suspend": return qsTr("Suspending…")
    case "hibernate": return qsTr("Hibernating…")
    default: return action
    }
  }

  function powerPrompt(action) {
    switch (action) {
    case "shutdown": return qsTr("Enter your password to shut down")
    case "reboot": return qsTr("Enter your password to restart")
    case "suspend": return qsTr("Enter your password to suspend")
    case "hibernate": return qsTr("Enter your password to hibernate")
    default: return ""
    }
  }

  function focusPassword() {
    if (!visible || !enabled) return
    if (backend && backend.lockedOut) return
    passwordField.forceActiveFocus()
  }

  function submit() {
    if (!backend || backend.authenticating || backend.lockedOut) return
    if (passwordField.text.length === 0) {
      showError(qsTr("Enter your password"))
      return
    }
    errorText = ""
    statusText = ""
    backend.Authenticate(passwordField.text)
  }

  function showError(message) {
    errorText = String(message || qsTr("Authentication failed"))
    statusText = ""
    passwordField.selectAll()
    focusPassword()
    shake.restart()
    card.errorShown()
  }

  function showSuccess() {
    errorText = ""
    statusText = qsTr("Authenticated")
    passwordField.text = ""
  }

  function showPowerProgress(action) {
    errorText = ""
    statusText = powerProgress(action)
    passwordField.text = ""
  }

  function clearPassword() {
    passwordField.text = ""
    errorText = ""
    statusText = ""
  }

  onVisibleChanged: {
    if (visible) focusPassword()
  }

  Component.onCompleted: focusPassword()

  // Same translucent, dark card as the login screen's password dialog.
  Rectangle {
    anchors.fill: parent
    radius: 8
    color: "#99252525"
    border.width: 1
    border.color: "#80000000"

    Rectangle {
      anchors.fill: parent
      anchors.margins: 1
      radius: 7
      color: "transparent"
      border.width: 1
      border.color: "#1affffff"
    }
  }

  Column {
    id: content

    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    anchors.leftMargin: 16
    anchors.rightMargin: 16
    anchors.topMargin: 20
    spacing: 0

    UserAvatar {
      anchors.horizontalCenter: parent.horizontalCenter
      width: 64
      height: 64
      radius: 13
      source: card.backend ? card.backend.currentUserAvatar : ""
      name: card.backend ? card.backend.currentUserDisplayName : ""
    }

    Text {
      width: parent.width
      topPadding: 10
      bottomPadding: 16
      text: card.backend
        ? (card.backend.currentUserDisplayName || card.backend.currentUserName)
        : ""
      color: "#ffffff"
      font.pixelSize: 15
      font.weight: Font.Medium
      horizontalAlignment: Text.AlignHCenter
      elide: Text.ElideRight
      renderType: Text.NativeRendering
    }

    Text {
      width: parent.width
      topPadding: 2
      visible: card.testMode && card.statusText.length === 0
      text: qsTr("Demo mode: any password unlocks, Esc goes back")
      color: "#99c9d5e8"
      font.pixelSize: 11
      horizontalAlignment: Text.AlignHCenter
      renderType: Text.NativeRendering
    }

    // Power actions still require authentication; explain what the next
    // password submission will do and allow cancelling it.
    Rectangle {
      id: powerBanner

      width: parent.width
      height: visible ? 38 : 0
      visible: card.backend && card.backend.pendingPowerAction.length > 0
      radius: 6
      color: "#2b8a6a32"
      border.width: 1
      border.color: "#4dcaa25a"

      Text {
        anchors.left: parent.left
        anchors.leftMargin: 12
        anchors.verticalCenter: parent.verticalCenter
        text: card.backend
          ? card.powerPrompt(card.backend.pendingPowerAction) : ""
        color: "#ffe6b8"
        font.pixelSize: 12
        renderType: Text.NativeRendering
      }

      LockButton {
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        width: 48
        height: 30
        text: qsTr("Cancel")
        onClicked: {
          if (card.backend) card.backend.CancelPowerAction()
          card.focusPassword()
        }
      }
    }

    Item {
      width: 1
      height: powerBanner.visible ? 10 : 0
    }

    Item {
      width: parent.width
      height: 36

      TextField {
        id: passwordField

        anchors.fill: parent
        rightPadding: 40
        leftPadding: 10
        verticalAlignment: TextInput.AlignVCenter
        placeholderText: card.backend && card.backend.lockedOut
          ? qsTr("Locked")
          : card.fingerprintListening ? qsTr("Password or fingerprint") : qsTr("Password")
        placeholderTextColor: "#b2ffffff"
        color: "#ffffff"
        selectionColor: "#0081ff"
        selectedTextColor: "#ffffff"
        font.pixelSize: 14
        echoMode: TextInput.Password
        passwordCharacter: "\u2022"
        inputMethodHints: Qt.ImhSensitiveData
          | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
        enabled: card.backend && !card.backend.authenticating
          && !card.backend.lockedOut
        onAccepted: card.submit()
        onTextEdited: {
          if (card.errorText.length > 0) card.errorText = ""
          if (card.statusText.length > 0) card.statusText = ""
        }

        background: Rectangle {
          radius: 6
          color: "#14ffffff"
          border.width: 1
          border.color: card.errorText.length > 0 ? card.warningColor
            : passwordField.activeFocus ? "#99ffffff" : "#00ffffff"

          Behavior on border.color {
            ColorAnimation { duration: 160; easing.type: Easing.OutCubic }
          }
        }
      }

      LockButton {
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        width: 32
        height: 28
        radius: 4
        iconSize: 16
        iconSource: {
          const action = card.backend ? card.backend.pendingPowerAction : ""
          if (action === "reboot") return "qrc:/lock/icons/action-reboot.svg"
          if (action === "shutdown") return "qrc:/lock/icons/action-shutdown.svg"
          if (action === "suspend") return "qrc:/lock/icons/power-suspend.svg"
          if (action === "hibernate") return "qrc:/lock/icons/power-hibernate.svg"
          return "qrc:/lock/icons/lock.svg"
        }
        enabled: card.backend && !card.backend.authenticating
          && !card.backend.lockedOut
          && passwordField.text.length > 0
        onClicked: card.submit()
      }
    }

    Item {
      width: 1
      height: 6
    }

    Row {
      id: messageRow

      property string shownText: ""
      readonly property string currentText: {
        if (card.errorText.length > 0) return card.errorText
        if (card.backend && card.backend.lockedOut) {
          return qsTr("Too many attempts. Try again in %n minute(s).", "",
                      card.backend.lockMinutes)
        }
        return card.statusText
      }
      readonly property bool active: currentText.length > 0
        || busyIndicator.visible

      onCurrentTextChanged: if (currentText.length > 0) shownText = currentText
      Component.onCompleted: shownText = currentText

      width: parent.width
      height: active ? Math.max(busyIndicator.visible ? 22 : 0,
                                message.implicitHeight) : 0
      clip: true
      spacing: 8

      Behavior on height {
        NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
      }

      BusyIndicator {
        id: busyIndicator

        anchors.verticalCenter: parent.verticalCenter
        width: 22
        height: 22
        running: card.backend && card.backend.authenticating
        visible: running
      }

      Text {
        id: message

        anchors.verticalCenter: parent.verticalCenter
        width: parent.width - (busyIndicator.visible ? 30 : 0)
        leftPadding: 4
        text: messageRow.shownText
        color: card.warning ? card.warningColor : "#b8d6c0"
        opacity: messageRow.currentText.length > 0 ? 1.0 : 0.0
        font.pixelSize: 12

        Behavior on opacity {
          NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
        }
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
      }
    }

  }

  SequentialAnimation {
    id: shake

    NumberAnimation {
      target: shakeTranslate
      property: "x"
      to: -8
      duration: 50
      easing.type: Easing.OutQuad
    }
    NumberAnimation {
      target: shakeTranslate
      property: "x"
      to: 7
      duration: 80
      easing.type: Easing.InOutQuad
    }
    NumberAnimation {
      target: shakeTranslate
      property: "x"
      to: -4
      duration: 70
      easing.type: Easing.InOutQuad
    }
    NumberAnimation {
      target: shakeTranslate
      property: "x"
      to: 2
      duration: 60
      easing.type: Easing.InOutQuad
    }
    NumberAnimation {
      target: shakeTranslate
      property: "x"
      to: 0
      duration: 50
      easing.type: Easing.OutQuad
    }
  }

}
