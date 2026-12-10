pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Rectangle {
    id: root
    required property var navidrome
    required property var translator
    property bool connected: true

    property string editingId: ""
    property bool creatingNew: false
    property string pendingRemoveId: ""
    property string pendingRemoveName: ""
    property string uploadMode: ""
    property bool uploadPasswordSaved: false
    readonly property var servers: navidrome ? navidrome.servers : []
    readonly property bool busy: navidrome ? (navidrome.saving || navidrome.testing || navidrome.testingUpload) : false

    FolderDialog {
        id: uploadFolderDialog
        title: root.t("navidrome_upload_choose_folder")
        onAccepted: {
            const raw = selectedFolder.toString()
            const localPath = raw.startsWith("file://") ? decodeURIComponent(raw.slice(7)) : raw
            uploadRemotePathField.text = localPath
        }
    }

    function t(key) {
        return translator.text(key, translator.language) || key
    }

    function resetForm(forNew) {
        creatingNew = Boolean(forNew)
        editingId = ""
        nameField.text = ""
        urlField.text = ""
        userField.text = ""
        passwordField.text = ""
        scrobbleSwitch.checked = true
        activateSwitch.checked = true
        uploadMode = ""
        uploadHostField.text = ""
        uploadPortField.text = ""
        uploadUserField.text = ""
        uploadRemotePathField.text = ""
        uploadIdentityField.text = ""
        uploadWebdavUrlField.text = ""
        uploadPasswordField.text = ""
        uploadPasswordSaved = false
        if (navidrome) navidrome.clearFeedback()
    }

    function isFormEmpty() {
        return urlField.text.trim().length === 0 &&
               userField.text.trim().length === 0 &&
               passwordField.text.length === 0 &&
               uploadHostField.text.trim().length === 0 &&
               uploadRemotePathField.text.trim().length === 0 &&
               uploadWebdavUrlField.text.trim().length === 0
    }

    function selectActiveServerIfIdle() {
        if (creatingNew || editingId.length > 0 || servers.length === 0 || !isFormEmpty())
            return
        const active = servers.find(s => Boolean(s.active)) || servers[0]
        if (active)
            editServer(active)
    }

    function editServer(server) {
        creatingNew = false
        editingId = String(server.id || "")
        nameField.text = String(server.name || "")
        urlField.text = String(server.base_url || "")
        userField.text = String(server.username || "")
        passwordField.text = ""
        scrobbleSwitch.checked = Boolean(server.scrobble_enabled !== undefined ? server.scrobble_enabled : true)
        activateSwitch.checked = Boolean(server.active)
        const u = server.upload || ({})
        uploadMode = String(u.mode || "")
        uploadHostField.text = String(u.host || "")
        uploadPortField.text = Number(u.port || 0) > 0 ? String(u.port) : ""
        uploadUserField.text = String(u.username || "")
        uploadRemotePathField.text = String(u.remote_path || "")
        uploadIdentityField.text = String(u.identity_file || "")
        uploadWebdavUrlField.text = String(u.webdav_url || "")
        uploadPasswordField.text = ""
        uploadPasswordSaved = Boolean(u.password_saved)
        if (navidrome) navidrome.clearFeedback()
    }

    function uploadPayload() {
        const u = {mode: uploadMode}
        if (uploadMode === "ssh") {
            u.host = uploadHostField.text.trim()
            const p = Number(uploadPortField.text.trim() || 0)
            u.port = isNaN(p) || p <= 0 ? 0 : Math.floor(p)
            u.username = uploadUserField.text.trim()
            u.remote_path = uploadRemotePathField.text.trim()
            u.identity_file = uploadIdentityField.text.trim()
        } else if (uploadMode === "local_dir") {
            u.remote_path = uploadRemotePathField.text.trim()
        } else if (uploadMode === "webdav") {
            u.webdav_url = uploadWebdavUrlField.text.trim()
            u.username = uploadUserField.text.trim()
            if (uploadPasswordField.text.length > 0)
                u.password = uploadPasswordField.text
        }
        return u
    }

    function canTestUpload() {
        if (uploadMode === "ssh")
            return uploadHostField.text.trim().length > 0 && uploadRemotePathField.text.trim().length > 0
        if (uploadMode === "local_dir")
            return uploadRemotePathField.text.trim().length > 0
        if (uploadMode === "webdav")
            return uploadWebdavUrlField.text.trim().length > 0
        return false
    }

    function uploadSummary(u) {
        if (!u || !u.configured)
            return ""
        if (u.mode === "ssh")
            return "SSH · " + (u.username ? (u.username + "@") : "") + u.host + ":" + u.remote_path
        if (u.mode === "local_dir")
            return root.t("navidrome_upload_mode_local_dir") + " · " + u.remote_path
        if (u.mode === "webdav")
            return "WebDAV · " + u.webdav_url
        return ""
    }

    function payload() {
        const data = {
            id: editingId,
            name: nameField.text.trim(),
            base_url: urlField.text.trim(),
            username: userField.text.trim(),
            scrobble_enabled: scrobbleSwitch.checked,
            activate: activateSwitch.checked,
            upload: uploadPayload()
        }
        if (passwordField.text.length > 0)
            data.password = passwordField.text
        return data
    }

    function save() {
        if (!navidrome) return
        creatingNew = false
        const data = payload()
        passwordField.text = ""
        uploadPasswordField.text = ""
        navidrome.saveServer(data)
    }

    function test() {
        if (!navidrome) return
        const data = payload()
        passwordField.text = ""
        uploadPasswordField.text = ""
        navidrome.testServer(data)
    }

    function testUploadChannel() {
        if (!navidrome) return
        const data = payload()
        uploadPasswordField.text = ""
        navidrome.testUpload(data)
    }

    Component.onCompleted: selectActiveServerIfIdle()

    onVisibleChanged: {
        if (!visible) {
            passwordField.text = ""
            uploadPasswordField.text = ""
        } else {
            selectActiveServerIfIdle()
            if (navidrome && connected)
                navidrome.refreshServers()
        }
    }

    Connections {
        target: root.navidrome
        function onServersChanged() {
            if (root.editingId.length > 0 && !root.servers.some(s => String(s.id || "") === root.editingId))
                root.resetForm(false)
            root.selectActiveServerIfIdle()
        }
    }

    implicitHeight: content.implicitHeight + 36
    radius: Theme.glassRadiusMd
    color: Theme.glassSurface
    border.color: Theme.glassBorder

    ColumnLayout {
        id: content
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 18
        spacing: 12

        Label {
            text: root.t("navidrome_settings_title")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontDialogTitle
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            text: root.t("navidrome_settings_help")
            wrapMode: Text.WordWrap
            color: Theme.textMuted
            font.pixelSize: Theme.fontCaption
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: root.servers.length > 0
            spacing: 8
            Label {
                text: root.t("navidrome_saved_servers")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBodySecondary
                font.weight: Font.Medium
            }
            Repeater {
                model: root.servers
                delegate: Rectangle {
                    id: card
                    required property var modelData
                    objectName: "navidromeServerCard_" + modelData.id
                    Layout.fillWidth: true
                    implicitHeight: serverRow.implicitHeight + 20
                    radius: Theme.glassRadiusSm
                    color: modelData.active ? Theme.glassSurfaceActive : Theme.glassSurface
                    border.color: modelData.active ? Theme.accentPrimary : Theme.glassBorder

                    RowLayout {
                        id: serverRow
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            RowLayout {
                                spacing: 6
                                Label {
                                    text: card.modelData.name || card.modelData.base_url
                                    color: Theme.textPrimary
                                    font.weight: Font.DemiBold
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                }
                                Rectangle {
                                    visible: Boolean(card.modelData.active)
                                    radius: 4
                                    color: Theme.accentPrimary
                                    implicitWidth: activeLbl.implicitWidth + 10
                                    implicitHeight: activeLbl.implicitHeight + 4
                                    Label {
                                        id: activeLbl
                                        anchors.centerIn: parent
                                        text: root.t("navidrome_active")
                                        color: Theme.textOnAccent
                                        font.pixelSize: 10
                                    }
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: card.modelData.username + " · " + card.modelData.base_url
                                color: Theme.textMuted
                                font.pixelSize: Theme.fontCaption
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: Boolean(card.modelData.upload && card.modelData.upload.configured)
                                text: root.uploadSummary(card.modelData.upload)
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontCaption
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: Boolean(card.modelData.credential_error)
                                text: card.modelData.credential_error ? root.t(String(card.modelData.credential_error)) : ""
                                color: Theme.statusError
                                font.pixelSize: Theme.fontCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: Boolean(card.modelData.upload && card.modelData.upload.credential_error)
                                text: card.modelData.upload && card.modelData.upload.credential_error ? root.t(String(card.modelData.upload.credential_error)) : ""
                                color: Theme.statusError
                                font.pixelSize: Theme.fontCaption
                                wrapMode: Text.WordWrap
                            }
                        }
                        TextButton {
                            visible: !card.modelData.active
                            text: root.t("navidrome_use")
                            subtle: true
                            enabled: root.connected && !root.busy
                            onClicked: root.navidrome.activateServer(String(card.modelData.id || ""))
                        }
                        TextButton {
                            text: root.t("edit")
                            subtle: true
                            enabled: root.connected && !root.busy
                            onClicked: root.editServer(card.modelData)
                        }
                        IconButton {
                            kind: "trash"
                            tooltipText: root.t("delete")
                            enabled: root.connected && !root.busy
                            onClicked: {
                                root.pendingRemoveId = String(card.modelData.id || "")
                                root.pendingRemoveName = String(card.modelData.name || card.modelData.base_url || "")
                                removeConfirm.open()
                            }
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.glassBorder }

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: root.t(root.editingId.length > 0 ? "navidrome_edit_server" : "navidrome_add_server")
                color: Theme.textPrimary
                font.weight: Font.DemiBold
            }
            TextButton {
                visible: root.editingId.length > 0
                text: root.t("navidrome_new_server")
                subtle: true
                onClicked: root.resetForm(true)
            }
        }

        Label { text: root.t("navidrome_server_name"); color: Theme.textSecondary }
        InputField {
            id: nameField
            objectName: "navidromeNameField"
            Layout.fillWidth: true
            placeholderText: root.t("navidrome_server_name_placeholder")
            maximumLength: 128
            enabled: root.connected && !root.busy
        }

        Label { text: root.t("navidrome_server_url"); color: Theme.textSecondary }
        InputField {
            id: urlField
            objectName: "navidromeUrlField"
            Layout.fillWidth: true
            placeholderText: "https://music.example.com"
            maximumLength: 2048
            enabled: root.connected && !root.busy
        }

        Label { text: root.t("navidrome_username"); color: Theme.textSecondary }
        InputField {
            id: userField
            objectName: "navidromeUserField"
            Layout.fillWidth: true
            placeholderText: root.t("navidrome_username_placeholder")
            maximumLength: 256
            enabled: root.connected && !root.busy
        }

        Label { text: root.t("navidrome_password"); color: Theme.textSecondary }
        InputField {
            id: passwordField
            objectName: "navidromePasswordField"
            Layout.fillWidth: true
            placeholderText: root.t(root.editingId.length > 0 ? "navidrome_password_keep" : "navidrome_password_placeholder")
            maximumLength: 4096
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            enabled: root.connected && !root.busy
        }

        ToggleSwitch {
            id: scrobbleSwitch
            objectName: "navidromeScrobbleSwitch"
            Layout.fillWidth: true
            text: root.t("navidrome_scrobble_enabled")
            checked: true
            enabled: root.connected && !root.busy
        }
        ToggleSwitch {
            id: activateSwitch
            Layout.fillWidth: true
            text: root.t("navidrome_set_active")
            checked: true
            enabled: root.connected && !root.busy
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.glassBorder }

        Label {
            text: root.t("navidrome_upload_section_title")
            color: Theme.textPrimary
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            text: root.t("navidrome_upload_section_help")
            color: Theme.textMuted
            font.pixelSize: Theme.fontCaption
            wrapMode: Text.WordWrap
        }

        Label { text: root.t("navidrome_upload_mode"); color: Theme.textSecondary }
        ChoiceField {
            id: uploadModeField
            objectName: "navidromeUploadModeField"
            Layout.fillWidth: true
            textRole: "label"
            valueRole: "value"
            model: [
                {value: "", label: root.t("navidrome_upload_mode_none")},
                {value: "ssh", label: root.t("navidrome_upload_mode_ssh")},
                {value: "local_dir", label: root.t("navidrome_upload_mode_local_dir")},
                {value: "webdav", label: "WebDAV"}
            ]
            currentIndex: Math.max(0, model.findIndex(o => o.value === root.uploadMode))
            enabled: root.connected && !root.busy
            onActivated: root.uploadMode = String(currentValue || "")
        }

        Label {
            visible: root.uploadMode === "ssh"
            text: root.t("navidrome_upload_ssh_host")
            color: Theme.textSecondary
        }
        InputField {
            id: uploadHostField
            objectName: "navidromeUploadHostField"
            visible: root.uploadMode === "ssh"
            Layout.fillWidth: true
            placeholderText: "main-vps"
            maximumLength: 253
            enabled: root.connected && !root.busy
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.uploadMode === "ssh"
            spacing: 8
            ColumnLayout {
                Layout.preferredWidth: 120
                spacing: 6
                Label { text: root.t("navidrome_upload_ssh_port"); color: Theme.textSecondary }
                InputField {
                    id: uploadPortField
                    objectName: "navidromeUploadPortField"
                    Layout.fillWidth: true
                    placeholderText: "22"
                    maximumLength: 5
                    enabled: root.connected && !root.busy
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: root.t("navidrome_upload_ssh_user"); color: Theme.textSecondary }
                InputField {
                    id: uploadUserField
                    objectName: "navidromeUploadUserField"
                    Layout.fillWidth: true
                    placeholderText: root.t("navidrome_upload_ssh_user_placeholder")
                    maximumLength: 64
                    enabled: root.connected && !root.busy
                }
            }
        }

        Label {
            visible: root.uploadMode === "ssh" || root.uploadMode === "local_dir"
            text: root.t(root.uploadMode === "ssh" ? "navidrome_upload_remote_path" : "navidrome_upload_local_path")
            color: Theme.textSecondary
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.uploadMode === "ssh" || root.uploadMode === "local_dir"
            spacing: 8
            InputField {
                id: uploadRemotePathField
                objectName: "navidromeUploadRemotePathField"
                Layout.fillWidth: true
                placeholderText: "/data/music"
                maximumLength: 1024
                enabled: root.connected && !root.busy
            }
            TextButton {
                visible: root.uploadMode === "local_dir"
                text: root.t("navidrome_upload_browse")
                subtle: true
                enabled: root.connected && !root.busy
                onClicked: uploadFolderDialog.open()
            }
        }

        Label {
            visible: root.uploadMode === "ssh"
            text: root.t("navidrome_upload_ssh_identity")
            color: Theme.textSecondary
        }
        InputField {
            id: uploadIdentityField
            objectName: "navidromeUploadIdentityField"
            visible: root.uploadMode === "ssh"
            Layout.fillWidth: true
            placeholderText: "~/.ssh/id_ed25519"
            maximumLength: 1024
            enabled: root.connected && !root.busy
        }

        Label {
            visible: root.uploadMode === "webdav"
            text: root.t("navidrome_upload_webdav_url")
            color: Theme.textSecondary
        }
        InputField {
            id: uploadWebdavUrlField
            objectName: "navidromeUploadWebdavUrlField"
            visible: root.uploadMode === "webdav"
            Layout.fillWidth: true
            placeholderText: "https://dav.example.com/music"
            maximumLength: 2048
            enabled: root.connected && !root.busy
        }

        Label {
            visible: root.uploadMode === "webdav"
            text: root.t("navidrome_upload_webdav_user")
            color: Theme.textSecondary
        }
        InputField {
            id: uploadWebdavUserField
            visible: root.uploadMode === "webdav"
            Layout.fillWidth: true
            text: uploadUserField.text
            onTextEdited: uploadUserField.text = text
            maximumLength: 256
            enabled: root.connected && !root.busy
        }

        Label {
            visible: root.uploadMode === "webdav"
            text: root.t("navidrome_password")
            color: Theme.textSecondary
        }
        InputField {
            id: uploadPasswordField
            objectName: "navidromeUploadPasswordField"
            visible: root.uploadMode === "webdav"
            Layout.fillWidth: true
            placeholderText: root.t(root.uploadPasswordSaved ? "navidrome_password_keep" : "navidrome_password_placeholder")
            maximumLength: 4096
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            enabled: root.connected && !root.busy
        }

        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: Theme.spaceSm
            TextButton {
                objectName: "navidromeSaveButton"
                text: root.t("save")
                enabled: root.connected && !root.busy && urlField.text.trim().length > 0 &&
                         userField.text.trim().length > 0 &&
                         (root.editingId.length > 0 || passwordField.text.length > 0)
                onClicked: root.save()
            }
            TextButton {
                objectName: "navidromeTestButton"
                text: root.t("navidrome_test_connection")
                subtle: true
                enabled: root.connected && !root.busy && urlField.text.trim().length > 0 &&
                         userField.text.trim().length > 0 &&
                         (root.editingId.length > 0 || passwordField.text.length > 0)
                onClicked: root.test()
            }
            TextButton {
                objectName: "navidromeTestUploadButton"
                visible: root.uploadMode.length > 0
                text: root.t("navidrome_test_upload")
                subtle: true
                enabled: root.connected && !root.busy && root.canTestUpload()
                onClicked: root.testUploadChannel()
            }
        }

        Label {
            objectName: "navidromeUploadTestFeedback"
            Layout.fillWidth: true
            visible: Boolean(root.navidrome && (root.navidrome.testingUpload || root.navidrome.uploadTestMessage.length > 0))
            text: !root.navidrome ? "" :
                  root.navidrome.testingUpload ? root.t("navidrome_upload_testing") :
                  root.navidrome.uploadTestConnected ? (root.t("navidrome_upload_test_ok") + " · " + root.navidrome.uploadTestMessage) :
                  root.t(root.navidrome.uploadTestMessage)
            color: root.navidrome && !root.navidrome.testingUpload && !root.navidrome.uploadTestConnected ? Theme.statusError : Theme.textMuted
            font.pixelSize: Theme.fontCaption
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
        }

        Label {
            objectName: "navidromeSettingsFeedback"
            Layout.fillWidth: true
            visible: Boolean(root.navidrome && (root.navidrome.saving || root.navidrome.testing || root.navidrome.error.length > 0 || root.navidrome.statusMessage.length > 0))
            text: !root.navidrome ? "" :
                  root.navidrome.testing ? root.t("navidrome_testing") :
                  root.navidrome.saving ? root.t("navidrome_saving") :
                  root.navidrome.error.length > 0 ? root.t(root.navidrome.error) :
                  root.t(root.navidrome.statusMessage)
            color: root.navidrome && root.navidrome.error.length > 0 ? Theme.statusError : Theme.textMuted
            font.pixelSize: Theme.fontCaption
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
        }
    }

    ConfirmationDialog {
        id: removeConfirm
        title: root.t("navidrome_remove_server_title")
        message: root.t("navidrome_remove_server_confirm").replace("%1", root.pendingRemoveName)
        confirmText: root.t("delete")
        onConfirmed: {
            if (root.navidrome && root.pendingRemoveId.length > 0)
                root.navidrome.removeServer(root.pendingRemoveId)
            root.pendingRemoveId = ""
            root.pendingRemoveName = ""
        }
    }
}
