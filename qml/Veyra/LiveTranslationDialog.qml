import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Live translation, in five tabs: what is recognized, how it is translated,
// how it is read aloud, which voice each character gets, and how it looks.
// The on/off switch and the status stay above the tabs.
DialogLayer {
    id: root
    objectName: "live-translation-dialog"
    key: "translation"
    title: qsTr("实时翻译")
    glyph: "type"
    dialogWidth: 600
    actions: [{ label: qsTr("完成"), primary: true }]
    onActionTriggered: dialogHost.close()

    // 0 recognition, 1 translation, 2 voice, 3 characters, 4 subtitle style.
    property int page: 0
    readonly property var pages: [
        {id: "0", label: qsTr("识别")},
        {id: "1", label: qsTr("翻译")},
        {id: "2", label: qsTr("朗读")},
        {id: "3", label: qsTr("角色")},
        {id: "4", label: qsTr("字幕")}
    ]
    readonly property var translation: veyra.liveTranslation || null
    readonly property bool supported: translation !== null && translation.supported
    readonly property int provider: translation ? translation.provider : 0
    readonly property int source: translation ? translation.recognitionSource : 0
    readonly property bool screenSource: source === 2
    readonly property int region: translation ? translation.screenRegion : 0
    readonly property rect customRegion: translation ? translation.customRegion : Qt.rect(0.08, 0.70, 0.84, 0.27)

    readonly property bool useVeyraAudio: translation !== null && translation.recognitionSource === 0
    readonly property bool englishOnly: useVeyraAudio && translation.recognitionModel === 0
    property bool showRecognitionFiles: false
    property bool recognitionDirectoryOpenFailed: false
    readonly property var recognitionSources: [
        {id: "0", label: qsTr("Veyra 音频")},
        {id: "1", label: qsTr("Windows 实时字幕（旧方式）"), disabled: !translation || !translation.windowsCaptionsSupported},
        {id: "2", label: qsTr("画面文字（采集卡 / PS5 字幕）"), disabled: !translation || !translation.screenTextSupported}
    ]
    readonly property var recognitionModels: [
        {id: "0", label: qsTr("Parakeet TDT · 英语")},
        {id: "1", label: qsTr("Whisper Turbo · 多语言")}
    ]
    readonly property var recognitionThreadOptions: [
        {id: "0", label: qsTr("自动")}, {id: "1", label: "1"}, {id: "2", label: "2"}, {id: "3", label: "3"},
        {id: "4", label: "4"}, {id: "5", label: "5"}, {id: "6", label: "6"}, {id: "7", label: "7"}, {id: "8", label: "8"}
    ]
    readonly property var voiceEngines: [
        {id: "0", label: qsTr("Windows 语音")},
        {id: "1", label: qsTr("Piper（更自然）")},
        {id: "2", label: qsTr("ElevenLabs（在线）")}
    ]
    readonly property var chars: translation && translation.characters ? translation.characters : null
    readonly property bool voiceOn: translation !== null && translation.voiceEnabled === true
    // A character without its own ElevenLabs voice uses the default one.
    readonly property var elevenChoices: [{id: "", label: qsTr("默认")}].concat(chars ? chars.elevenVoices : [])
    readonly property var subtitleLineOptions: [{id: "1", label: "1"}, {id: "2", label: "2"}, {id: "3", label: "3"}]
    readonly property int subtitleSize: veyra.preferences.liveSubtitleSize || veyra.preferences.subtitleSize || 22
    readonly property color subtitleColor: veyra.preferences.liveSubtitleColor || "#ffffff"
    readonly property real subtitleShadow: (veyra.preferences.liveSubtitleShadow ?? -1) >= 0
        ? veyra.preferences.liveSubtitleShadow : ((veyra.preferences.subtitleOutline ?? 2) > 0 ? 1.8 : 0)
    readonly property int subtitleLines: Math.min(3, Math.max(1,
        veyra.preferences.liveSubtitleLines || (veyra.preferences.subtitleLines ?? 2)))
    property bool editingColor: false
    readonly property int positionMode: veyra.preferences.liveSubtitlePosition ?? 0
    readonly property int positionX: veyra.preferences.liveSubtitleX ?? 50
    readonly property int positionY: veyra.preferences.liveSubtitleY ?? 20
    readonly property var positionOptions: [{id:"0",label:qsTr("自动")},{id:"1",label:qsTr("自定义位置")}]
    function setChannel(channel, value) {
        const rgb = [subtitleColor.r, subtitleColor.g, subtitleColor.b]
        rgb[channel] = Math.round(value) / 255
        veyra.setPreference("liveSubtitleColor", Qt.rgba(rgb[0], rgb[1], rgb[2], 1).toString())
    }
    readonly property var regions: [
        {id: "0", label: qsTr("底部字幕")},
        {id: "1", label: qsTr("底部整行")},
        {id: "2", label: qsTr("顶部字幕")},
        {id: "3", label: qsTr("整个画面")},
        {id: "4", label: qsTr("自定义区域")}
    ]
    function setRegion(x, y, w, h) {
        if (root.translation) root.translation.customRegion = Qt.rect(x, y, w, h)
    }
    readonly property var providers: [
        {id: "0", label: qsTr("本地模型")},
        {id: "1", label: qsTr("自定义 API（OpenAI 兼容）")},
        {id: "2", label: "MyMemory"}
    ]
    readonly property var languages: [
        {id: "zh-CN", label: qsTr("简体中文")}, {id: "zh-TW", label: qsTr("繁體中文")},
        {id: "en", label: "English"}, {id: "ja", label: "日本語"}, {id: "ko", label: "한국어"},
        {id: "fr", label: "Français"}, {id: "de", label: "Deutsch"}, {id: "es", label: "Español"},
        {id: "pt-BR", label: "Português (Brasil)"}, {id: "ru", label: "Русский"},
        {id: "it", label: "Italiano"}, {id: "ar", label: "العربية"},
        {id: "th", label: "ไทย"}, {id: "vi", label: "Tiếng Việt"}
    ]
    readonly property var sourceLanguages: provider === 2 ? languages :
        [{id: "", label: qsTr("自动识别原文") }].concat(languages)
    function languageLabel(options, value) {
        return options.find(option => option.id === value)?.label || value
    }
    readonly property bool elevenEngine: translation !== null && translation.voiceEngine === 2
    readonly property bool charactersReady: chars !== null && chars.enabled && chars.modelInstalled && useVeyraAudio

    DialogGroup {
        VRow {
            label: qsTr("在画面上显示实时翻译")
            hintBelow: true
            hint: root.useVeyraAudio
                ? qsTr("识别播放中的声音，翻译后的字幕显示在 Veyra 预览画面内。")
                : root.supported
                ? (root.screenSource
                    ? qsTr("读取画面上的英文字幕等文字并翻译，译文显示在 Veyra 预览画面内。")
                    : qsTr("使用 Windows 实时字幕识别系统播放的声音，译文显示在 Veyra 预览画面内。"))
                : (root.screenSource ? qsTr("画面文字识别需要 Windows 10 或更新版本")
                                     : qsTr("实时翻译需要 Windows 11 22H2 或更新版本"))
            VSwitch {
                objectName: "live-translation-enabled"
                enabled: root.supported
                checked: root.translation ? root.translation.enabled : false
                onToggled: value => { root.translation.enabled = value }
            }
        }
    }
    Text {
        objectName: "live-translation-status"
        Layout.fillWidth: true
        Layout.topMargin: 6
        visible: text.length > 0
        text: root.translation ? root.translation.status : ""
        color: Theme.t2
        font.family: Theme.fontUi
        font.pixelSize: Theme.fsBody
        wrapMode: Text.Wrap
    }
    Text {
        Layout.fillWidth: true
        visible: root.translation && root.translation.enabled &&
            (root.translation.recognitionRtf > 0 || root.translation.averageTranslationMs > 0 || root.translation.skippedSentences > 0)
        text: !root.translation ? "" : qsTr("识别实时倍率 %1 · 翻译平均 %2 ms · 跳过 %3 句")
            .arg(Number(root.translation.recognitionRtf ?? 0).toFixed(2))
            .arg(Math.round(root.translation.averageTranslationMs ?? 0))
            .arg(root.translation.skippedSentences ?? 0)
        color: Theme.t3
        font.family: Theme.fontUi
        font.pixelSize: 12
        wrapMode: Text.Wrap
    }

    VSeg {
        objectName: "live-translation-pages"
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 12
        Layout.bottomMargin: 2
        visible: root.supported
        options: root.pages
        current: String(root.page)
        onPicked: id => { root.page = Number(id) }
    }

    // --- Recognition: where the original text comes from ---------------------
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0
        Layout.topMargin: 10
        visible: root.page === 0 || !root.supported
        DialogGroup {
            VRow {
                visible: root.translation !== null
                label: qsTr("字幕来源")
                hintBelow: true
                hint: root.screenSource
                    ? qsTr("用 Windows 文字识别（OCR）读取画面上的字幕：采集卡、PS5 远程游玩、Xbox/电脑串流或视频。")
                    : root.useVeyraAudio ? qsTr("识别播放中的声音，翻译后的字幕显示在 Veyra 预览画面内。")
                                         : qsTr("识别系统播放的声音。")
                VSelect {
                    objectName: "live-translation-source"
                    implicitWidth: 248
                    options: root.recognitionSources
                    value: root.languageLabel(options, String(root.source))
                    onPicked: id => { root.translation.recognitionSource = Number(id) }
                }
            }
            VRow {
                visible: root.supported && root.source === 1
                label: qsTr("语音识别")
                hintBelow: true
                hint: qsTr("首次使用请在 Windows 下载语音包，并保持实时字幕窗口打开。")
                VButton {
                    objectName: "live-translation-windows"
                    text: qsTr("打开系统字幕")
                    onClicked: root.translation.openWindowsCaptions()
                }
            }
            VRow {
                visible: root.supported && root.screenSource
                label: qsTr("识别区域")
                hintBelow: true
                hint: root.region === 0 || root.region === 2
                    ? qsTr("只读取这一部分画面，并只保留居中的字幕，忽略两侧的界面文字。")
                    : qsTr("只读取这一部分画面。区域越小，识别越快、越准确。")
                VSelect {
                    objectName: "live-translation-region"
                    implicitWidth: 224
                    options: root.regions
                    value: root.regions[Math.max(0, Math.min(root.regions.length - 1, root.region))].label
                    onPicked: id => { root.translation.screenRegion = Number(id) }
                }
            }
            // What the last read found, so it is visible whether the area holds the subtitles.
            Text {
                objectName: "live-translation-reading"
                Layout.fillWidth: true
                visible: root.supported && root.screenSource && root.translation !== null && root.translation.enabled
                readonly property string reading: root.translation && root.translation.screenReading ? root.translation.screenReading : ""
                readonly property int words: root.translation && root.translation.screenWords ? root.translation.screenWords : 0
                text: reading.length ? qsTr("画面上读到：%1").arg(reading)
                    : words > 0 ? qsTr("读到 %1 个词，但不像居中的字幕").arg(words)
                    : qsTr("识别区域内暂时没有文字")
                color: reading.length ? Theme.t2 : Theme.t3
                font.family: Theme.fontUi
                font.pixelSize: 12
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }
            VRow {
                visible: root.supported && root.screenSource && root.region === 4
                label: qsTr("区域左边")
                VSlider {
                    objectName: "live-translation-region-left"
                    implicitWidth: 170
                    from: 0; to: 0.95; inputScale: 100
                    valueFromModel: true // the model clamps the region; the knob follows it
                    value: root.customRegion.x
                    onMoved: value => root.setRegion(value, root.customRegion.y, root.customRegion.width, root.customRegion.height)
                }
            }
            VRow {
                visible: root.supported && root.screenSource && root.region === 4
                label: qsTr("区域宽度")
                VSlider {
                    implicitWidth: 170
                    from: 0.05; to: 1; inputScale: 100
                    valueFromModel: true
                    value: root.customRegion.width
                    onMoved: value => root.setRegion(root.customRegion.x, root.customRegion.y, value, root.customRegion.height)
                }
            }
            VRow {
                visible: root.supported && root.screenSource && root.region === 4
                label: qsTr("区域上边")
                VSlider {
                    implicitWidth: 170
                    from: 0; to: 0.95; inputScale: 100
                    valueFromModel: true // the model clamps the region; the knob follows it
                    value: root.customRegion.y
                    onMoved: value => root.setRegion(root.customRegion.x, value, root.customRegion.width, root.customRegion.height)
                }
            }
            VRow {
                visible: root.supported && root.screenSource && root.region === 4
                label: qsTr("区域高度")
                VSlider {
                    implicitWidth: 170
                    from: 0.05; to: 1; inputScale: 100
                    valueFromModel: true
                    value: root.customRegion.height
                    onMoved: value => root.setRegion(root.customRegion.x, root.customRegion.y, root.customRegion.width, value)
                }
            }
        }
        DialogGroup {
            visible: root.useVeyraAudio
            VRow {
                label: qsTr("语音识别模型")
                VSelect {
                    objectName: "live-translation-recognition-model"
                    implicitWidth: 248
                    options: root.recognitionModels
                    value: root.translation ? root.languageLabel(options, String(root.translation.recognitionModel)) : ""
                    enabled: root.translation && !root.translation.recognitionDownloading
                    onPicked: id => { root.translation.recognitionModel = Number(id) }
                }
            }
            VRow {
                label: root.translation && root.translation.recognitionInstalled ? qsTr("识别模型已就绪") : qsTr("识别模型按需下载")
                hintBelow: true
                hint: (root.englishOnly
                    ? qsTr("NVIDIA Parakeet · 仅识别英语 · CC BY 4.0")
                    : qsTr("OpenAI Whisper · MIT · 建议性能较强的 CPU"))
                    + qsTr(" · 首次下载 %1 MB").arg(root.translation ? Math.ceil(root.translation.recognitionBytes / 1000000) : 0)
                RowLayout {
                    VButton {
                        objectName: "live-translation-recognition-download"
                        text: root.translation && root.translation.recognitionDownloading ? qsTr("取消下载")
                              : root.translation && root.translation.recognitionRuntimeUpdateAvailable ? qsTr("更新组件") : qsTr("下载模型")
                        enabled: root.translation && (root.translation.recognitionDownloading
                            || !root.translation.recognitionInstalled
                            || (root.translation.recognitionRuntimeUpdateAvailable && !root.translation.enabled))
                        onClicked: {
                            if (root.translation.recognitionDownloading) root.translation.cancelRecognitionDownload()
                            else root.translation.downloadRecognitionModel()
                        }
                    }
                    VButton {
                        objectName: "live-translation-recognition-delete"
                        visible: root.translation && root.translation.recognitionInstalled
                        enabled: root.translation && !root.translation.enabled && !root.translation.recognitionDownloading
                        text: qsTr("删除模型")
                        onClicked: root.translation.deleteRecognitionModel()
                    }
                }
            }
            VRow {
                objectName: "live-translation-recognition-install"
                label: qsTr("手动安装")
                hintBelow: true
                hint: root.showRecognitionFiles && root.translation
                    ? qsTr("按下列结构放入文件，再点「下载模型」检查。") + "\n"
                        + root.translation.recognitionDirectory + "\n" + root.translation.recognitionInstallLayout
                    : ""
                RowLayout {
                    VButton {
                        objectName: "live-translation-recognition-install-toggle"
                        text: root.showRecognitionFiles ? qsTr("收起") : qsTr("显示")
                        onClicked: root.showRecognitionFiles = !root.showRecognitionFiles
                    }
                    VButton {
                        objectName: "live-translation-recognition-install-open"
                        visible: root.showRecognitionFiles
                        text: qsTr("打开目录")
                        onClicked: root.recognitionDirectoryOpenFailed = !root.translation.openRecognitionDirectory()
                    }
                }
            }
            Text {
                visible: root.showRecognitionFiles && root.recognitionDirectoryOpenFailed
                Layout.fillWidth: true
                color: Theme.t2
                wrapMode: Text.Wrap
                text: root.translation ? qsTr("无法打开目录：%1").arg(root.translation.recognitionDirectory) : ""
            }
            ProgressBar {
                objectName: "live-translation-recognition-progress"
                Layout.fillWidth: true
                visible: root.translation !== null && root.translation.recognitionDownloading
                value: root.translation ? root.translation.recognitionProgress : 0
            }
            VRow {
                objectName: "live-translation-recognition-threads"
                label: qsTr("识别线程")
                hintBelow: true
                hint: root.translation && root.translation.recognitionEffectiveThreads > 0
                    && root.translation.recognitionEffectiveThreads !== root.translation.recognitionThreads
                    ? qsTr("实际使用 %1 个线程").arg(root.translation.recognitionEffectiveThreads) : ""
                VSelect {
                    options: root.recognitionThreadOptions
                    value: root.translation ? root.languageLabel(options, String(root.translation.recognitionThreads)) : ""
                    onPicked: id => { root.translation.recognitionThreads = Number(id) }
                }
            }
            Text {
                objectName: "live-translation-recognition-status"
                Layout.fillWidth: true
                text: root.translation ? root.translation.recognitionStatus : ""
                visible: text.length > 0
                color: Theme.t2
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsBody
                wrapMode: Text.Wrap
            }
        }
    }

    // --- Translation ----------------------------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0
        Layout.topMargin: 10
        visible: root.page === 1 && root.supported
        DialogGroup {
            VRow {
                visible: root.supported
                label: qsTr("翻译引擎")
                hintBelow: true
                hint: root.provider === 0
                    ? qsTr("在本机运行，字幕文本留在本机。")
                    : qsTr("启用后会把识别出的字幕文本发送给所选服务。")
                VSelect {
                    objectName: "live-translation-provider"
                    implicitWidth: 224
                    options: root.providers
                    value: root.providers[root.provider].label
                    onPicked: id => { root.translation.provider = Number(id) }
                }
            }
            VRow {
                visible: root.supported
                label: qsTr("原文语言")
                hintBelow: root.screenSource
                hint: root.screenSource ? qsTr("画面文字按此语言识别，“自动识别原文”按英语识别；其他语言需在 Windows 中安装对应语言。") : ""
                VSelect {
                    enabled: !root.englishOnly
                    options: root.sourceLanguages
                    value: root.translation ? root.languageLabel(options, root.translation.sourceLanguage) : ""
                    onPicked: id => { root.translation.sourceLanguage = id }
                }
            }
            VRow {
                visible: root.supported
                label: qsTr("翻译成")
                VSelect {
                    objectName: "live-translation-target"
                    options: root.languages
                    value: root.translation ? root.languageLabel(options, root.translation.targetLanguage) : ""
                    onPicked: id => { root.translation.targetLanguage = id }
                }
            }
            VRow {
                visible: root.supported
                label: qsTr("同时显示原文")
                VSwitch {
                    checked: root.translation ? root.translation.showOriginal : true
                    onToggled: value => { root.translation.showOriginal = value }
                }
            }
            VRow {
                visible: root.supported && root.useVeyraAudio && root.provider === 0
                objectName: "live-translation-draft"
                label: qsTr("翻译正在说的句子")
                hintBelow: true
                hint: qsTr("句子说完前先以斜体显示预览译文，说完后替换为最终译文。语音只朗读最终译文。")
                VSwitch {
                    checked: root.translation ? root.translation.translateDraft : true
                    onToggled: value => { root.translation.translateDraft = value }
                }
            }
        }
        DialogGroup {
            visible: root.supported && root.provider === 0
            VRow {
                label: root.translation && root.translation.modelInstalled ? qsTr("本地模型已就绪") : qsTr("本地模型")
                hintBelow: true
                hint: qsTr("Qwen2.5 1.5B Q4 与显卡/CPU 运行库 · 按需下载 %1 GB")
                    .arg(root.translation ? (root.translation.downloadBytes / 1000000000).toFixed(2) : "")
                RowLayout {
                    VButton {
                        objectName: "live-translation-download"
                        text: root.translation && root.translation.downloading ? qsTr("取消下载")
                            : root.translation && root.translation.modelInstalled ? qsTr("验证运行库") : qsTr("下载模型")
                        enabled: root.translation !== null && (!root.translation.enabled || root.translation.downloading
                            || !root.translation.modelInstalled)
                        onClicked: {
                            if (root.translation.downloading) root.translation.cancelModelDownload()
                            else root.translation.downloadModel()
                        }
                    }
                }
            }
            VRow {
                label: qsTr("用显卡运行本地模型")
                hintBelow: true
                hint: qsTr("用显卡（Vulkan）翻译，每句只需不到一秒；没有可用显卡时自动改用 CPU。")
                VSwitch {
                    objectName: "live-translation-gpu"
                    checked: root.translation && root.translation.useGpu !== undefined ? root.translation.useGpu : true
                    onToggled: value => { root.translation.useGpu = value }
                }
            }
            ProgressBar {
                objectName: "live-translation-progress"
                Layout.fillWidth: true
                visible: root.translation !== null && root.translation.downloading
                value: root.translation ? root.translation.downloadProgress : 0
            }
        }

        DialogGroup {
            visible: root.supported && root.provider === 1
            VRow {
                label: qsTr("接口地址")
                DialogTextField {
                    objectName: "live-translation-api-base"
                    implicitWidth: 248
                    placeholder: "https://example.com/v1"
                    text: root.translation ? root.translation.apiBase : ""
                    onTyped: value => { root.translation.apiBase = value }
                }
            }
            VRow {
                label: qsTr("接口模型名")
                DialogTextField {
                    implicitWidth: 248
                    text: root.translation ? root.translation.apiModel : ""
                    onTyped: value => { root.translation.apiModel = value }
                }
            }
            VRow {
                label: "API Key"
                hint: qsTr("仅本次运行有效")
                DialogTextField {
                    implicitWidth: 248
                    echoMode: TextInput.Password
                    onTyped: value => { if (root.translation) root.translation.setApiKey(value) }
                }
            }
        }
    }

    // --- Reading translations aloud --------------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0
        Layout.topMargin: 10
        visible: root.page === 2 && root.supported
        DialogGroup {
            VRow {
                visible: root.supported
                objectName: "live-translation-voice"
                label: qsTr("朗读译文")
                hintBelow: true
                hint: !root.translation ? ""
                    : root.translation.voiceName.length > 0
                        ? qsTr("Windows 语音：%1").arg(root.translation.voiceName)
                        : qsTr("Windows 没有此语言的语音。请在 设置 > 时间和语言 > 语音 中添加。")
                VSwitch {
                    checked: root.translation ? root.translation.voiceEnabled : false
                    onToggled: value => { root.translation.voiceEnabled = value }
                }
            }
            VRow {
                visible: root.supported && root.translation && root.translation.voiceEnabled
                objectName: "live-translation-voice-engine"
                label: qsTr("语音引擎")
                hintBelow: true
                hint: root.translation && root.translation.voiceEngine === 1
                    && !root.translation.targetLanguage.toLowerCase().startsWith("fr")
                    ? qsTr("Piper 目前只有法语语音，其他语言使用 Windows 语音。") : ""
                VSelect {
                    implicitWidth: 224
                    options: root.voiceEngines
                    value: root.translation ? root.voiceEngines[root.translation.voiceEngine].label : ""
                    onPicked: id => { root.translation.voiceEngine = Number(id) }
                }
            }
            VRow {
                visible: root.supported && root.translation && root.translation.voiceEnabled
                    && root.translation.voiceEngine === 1
                label: root.translation && root.translation.piperInstalled ? qsTr("Piper 语音已就绪") : qsTr("Piper 语音按需下载")
                hintBelow: true
                hint: (root.translation && root.translation.piperStatus.length > 0 ? root.translation.piperStatus + " · " : "")
                    + qsTr("Piper · SIWIS 法语 · 数据 CC BY 4.0 · 本机运行")
                    + qsTr(" · 首次下载 %1 MB").arg(root.translation ? Math.ceil(root.translation.piperBytes / 1000000) : 0)
                VButton {
                    objectName: "live-translation-piper-download"
                    text: root.translation && root.translation.piperDownloading ? qsTr("取消下载") : qsTr("下载模型")
                    enabled: root.translation && (!root.translation.piperInstalled || root.translation.piperDownloading)
                    onClicked: {
                        if (root.translation.piperDownloading) root.translation.cancelPiperDownload()
                        else root.translation.downloadPiper()
                    }
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: root.translation !== null && root.translation.voiceEnabled && root.translation.piperDownloading
                value: root.translation ? root.translation.piperProgress : 0
            }
            VRow {
                visible: root.supported && root.translation && root.translation.voiceEnabled
                label: qsTr("语音音量")
                VSlider {
                    implicitWidth: 170
                    from: 0; to: 100
                    valueFromModel: true
                    value: root.translation ? root.translation.voiceVolume : 100
                    onMoved: value => { root.translation.voiceVolume = Math.round(value) }
                }
            }
            VRow {
                visible: root.supported && root.translation && root.translation.voiceEnabled
                label: qsTr("朗读时的节目音量")
                hintBelow: true
                hint: qsTr("朗读期间降低游戏或视频的声音，结束后恢复。")
                VSlider {
                    implicitWidth: 170
                    from: 0; to: 100
                    valueFromModel: true
                    value: root.translation ? root.translation.voiceDuck : 35
                    onMoved: value => { root.translation.voiceDuck = Math.round(value) }
                }
            }
        }
        DialogGroup {
            visible: root.supported && root.voiceOn && root.translation.voiceEngine === 2
            VRow {
                label: qsTr("ElevenLabs API 密钥")
                hintBelow: true
                hint: root.chars && root.chars.elevenKeySaved
                    ? qsTr("已保存在 Windows 凭据管理器。只发送要朗读的译文文本，不发送游戏声音。")
                    : qsTr("保存在 Windows 凭据管理器，不写入 Veyra 设置文件。按字符计费。")
                RowLayout {
                    DialogTextField {
                        id: elevenKeyField
                        visible: root.chars && !root.chars.elevenKeySaved
                        implicitWidth: 200
                        echoMode: TextInput.Password
                    }
                    VButton {
                        text: root.chars && root.chars.elevenKeySaved ? qsTr("删除密钥") : qsTr("保存")
                        onClicked: {
                            if (root.chars.elevenKeySaved) root.chars.forgetElevenKey()
                            else if (root.chars.saveElevenKey(elevenKeyField.text)) elevenKeyField.text = ""
                        }
                    }
                }
            }
            VRow {
                visible: root.chars && root.chars.elevenKeySaved
                label: qsTr("默认 ElevenLabs 语音")
                hintBelow: true
                hint: root.chars ? root.chars.elevenStatus : ""
                RowLayout {
                    VSelect {
                        implicitWidth: 230
                        options: root.chars ? root.chars.elevenVoices : []
                        value: root.chars ? root.languageLabel(options, root.chars.elevenDefaultVoice) : ""
                        onPicked: id => { root.chars.elevenDefaultVoice = id }
                    }
                    VButton {
                        text: qsTr("刷新")
                        onClicked: root.chars.refreshElevenVoices()
                    }
                }
            }
        }
    }

    // --- Characters: one voice per speaker -------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0
        Layout.topMargin: 10
        visible: root.page === 3 && root.supported
        DialogNote {
            visible: !root.useVeyraAudio
            text: qsTr("区分角色需要把字幕来源设为“Veyra 音频”。")
        }
        DialogNote {
            visible: root.useVeyraAudio && !root.voiceOn
            text: qsTr("先在“朗读”页开启朗读译文，角色的语音才会被读出来。")
        }
        DialogSection { text: qsTr("角色语音"); visible: root.useVeyraAudio }
        DialogGroup {
            visible: root.useVeyraAudio
            VRow {
                objectName: "live-translation-characters"
                label: qsTr("不同角色使用不同语音")
                hintBelow: true
                hint: root.translation && root.translation.voiceEngine === 1
                    ? qsTr("Piper 只有一个法语语音；请改用 Windows 或 ElevenLabs 来区分角色。")
                    : qsTr("自动按声音区分说话人。点播放试听，给声音起名（例如 Jason），再选它的语音。")
                VSwitch {
                    checked: root.chars ? root.chars.enabled : false
                    onToggled: value => { root.chars.enabled = value }
                }
            }
            VRow {
                visible: root.chars && root.chars.enabled
                label: root.chars && root.chars.modelInstalled ? qsTr("声纹模型已就绪") : qsTr("声纹模型按需下载")
                hintBelow: true
                hint: (root.chars && root.chars.modelStatus.length > 0 ? root.chars.modelStatus + " · " : "")
                    + qsTr("3D-Speaker CAM++ · Apache-2.0 · 本机运行")
                    + qsTr(" · 首次下载 %1 MB").arg(root.chars ? Math.ceil(root.chars.modelBytes / 1000000) : 0)
                VButton {
                    text: root.chars && root.chars.modelDownloading ? qsTr("取消下载") : qsTr("下载模型")
                    enabled: root.chars && (!root.chars.modelInstalled || root.chars.modelDownloading)
                    onClicked: {
                        if (root.chars.modelDownloading) root.chars.cancelModelDownload()
                        else root.chars.downloadModel()
                    }
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: root.chars !== null && root.chars.enabled && root.chars.modelDownloading
                value: root.chars ? root.chars.modelProgress : 0
            }
            VRow {
                visible: root.chars && root.chars.enabled && root.chars.modelInstalled
                label: qsTr("识别阈值")
                hintBelow: true
                hint: qsTr("相似度达到此值才算同一个声音。一个人被分成多个声音时调低，不同的人被混在一起时调高。")
                VSlider {
                    implicitWidth: 170
                    from: 20; to: 90
                    valueFromModel: true
                    value: root.chars ? root.chars.threshold : 50
                    onMoved: value => { root.chars.threshold = Math.round(value) }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.charactersReady
            DialogSection {
                Layout.fillWidth: true
                text: root.chars && root.chars.voiceCount > 0
                    ? qsTr("识别到的声音（%1）").arg(root.chars.voiceCount) : qsTr("识别到的声音")
            }
            VButton {
                Layout.topMargin: 10
                visible: root.chars && root.chars.unnamedCount > 0
                ghost: true
                text: qsTr("清除未命名的声音")
                onClicked: root.chars.clearUnnamed()
            }
        }
        Text {
            objectName: "live-translation-last-speaker"
            Layout.fillWidth: true
            Layout.bottomMargin: 6
            visible: root.charactersReady
            text: !root.chars || !root.chars.lastLineAvailable ? qsTr("最近一句：等待对白…")
                : root.chars.lastSpeaker.length === 0 ? qsTr("最近一句：未识别（最高相似度 %1%）").arg(Math.round(root.chars.lastScore * 100))
                : root.chars.lastNew ? qsTr("最近一句：%1（新声音）").arg(root.chars.lastSpeaker)
                : qsTr("最近一句：%1（相似度 %2%）").arg(root.chars.lastSpeaker).arg(Math.round(root.chars.lastScore * 100))
            color: Theme.t2
            font.family: Theme.fontUi
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
        DialogGroup {
            visible: root.charactersReady
            Text {
                Layout.fillWidth: true
                Layout.topMargin: 6
                Layout.bottomMargin: 6
                visible: root.chars && root.chars.voiceCount === 0
                text: qsTr("还没有识别到声音。播放有对白的内容，每个新的声音都会出现在这里。")
                color: Theme.t3
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsBody
                wrapMode: Text.Wrap
            }
            Repeater {
                objectName: "live-translation-voices"
                model: root.charactersReady ? root.chars.voices : null
                delegate: RowLayout {
                    id: voiceRow
                    required property int index
                    required property string label
                    required property string name
                    required property bool named
                    required property int samples
                    required property string windowsVoice
                    required property string elevenVoice
                    required property bool hasClip
                    required property real seconds
                    required property bool current
                    required property bool playing
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Layout.bottomMargin: 4
                    spacing: 8
                    VButton {
                        objectName: "live-translation-voice-play-" + voiceRow.index
                        icon: true
                        iconName: voiceRow.playing ? "pause" : "play"
                        tip: voiceRow.playing ? qsTr("停止") : qsTr("试听这个声音")
                        enabled: voiceRow.hasClip
                        opacity: enabled ? 1 : 0.4
                        onClicked: root.chars.playVoice(voiceRow.index)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        DialogTextField {
                            Layout.fillWidth: true
                            placeholder: voiceRow.label + qsTr(" · 输入角色名")
                            text: voiceRow.name
                            onEdited: value => root.chars.renameVoice(voiceRow.index, value)
                        }
                        RowLayout {
                            spacing: 6
                            Rectangle {
                                visible: voiceRow.current
                                implicitWidth: 6; implicitHeight: 6; radius: 3
                                color: Theme.accent
                            }
                            Text {
                                text: (voiceRow.current ? qsTr("正在说话 · ") : "")
                                    + qsTr("%1 句").arg(voiceRow.samples)
                                    + (voiceRow.hasClip ? qsTr(" · 样本 %1 秒").arg(voiceRow.seconds.toFixed(1))
                                                        : voiceRow.named ? qsTr(" · 再次说话后可试听") : "")
                                color: voiceRow.current ? Theme.t2 : Theme.t3
                                font.family: Theme.fontUi
                                font.pixelSize: 11
                            }
                        }
                    }
                    VSelect {
                        Layout.alignment: Qt.AlignTop
                        implicitWidth: 160
                        options: root.elevenEngine ? root.elevenChoices : root.chars.windowsVoices
                        value: root.languageLabel(options, root.elevenEngine ? voiceRow.elevenVoice : voiceRow.windowsVoice)
                        onPicked: id => {
                            if (root.elevenEngine) root.chars.setElevenVoice(voiceRow.index, id)
                            else root.chars.setWindowsVoice(voiceRow.index, id)
                        }
                    }
                    VButton {
                        Layout.alignment: Qt.AlignTop
                        icon: true
                        ghost: true
                        iconName: "trash"
                        tip: qsTr("删除")
                        onClicked: root.chars.removeVoice(voiceRow.index)
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.topMargin: 6
            visible: root.charactersReady && root.chars.voiceCount > 0
            text: qsTr("只保存已命名的声音（只保存声纹，不保存录音）。给两个声音起同一个名字即可合并。")
            color: Theme.t3
            font.family: Theme.fontUi
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
    }

    // --- Subtitle style ---------------------------------------------------------
    ColumnLayout {
        id: styleSection
        Layout.fillWidth: true
        spacing: 0
        Layout.topMargin: 10
        visible: root.page === 4 && root.supported
        DialogSection { text: qsTr("字幕样式") }
        DialogGroup {
            visible: root.supported
            Rectangle {
                objectName: "live-subtitle-preview"
                Layout.fillWidth: true
                implicitHeight: Math.max(92, sample.contentHeight + 22)
                radius: 10
                color: Theme.videoBlack
                border.width: 1
                border.color: Theme.stroke
                clip: true
                Text {
                    anchors.centerIn: parent
                    anchors.horizontalCenterOffset: root.subtitleShadow
                    anchors.verticalCenterOffset: root.subtitleShadow
                    visible: root.subtitleShadow > 0
                    width: sample.width
                    text: sample.text
                    font: sample.font
                    color: Qt.rgba(0, 0, 0, 0.59)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
                // A lighter sample background makes both the dark shadow and the
                // foreground colour visible while editing.
                gradient: Gradient {
                    GradientStop { position: 0; color: "#6c7685" }
                    GradientStop { position: 1; color: "#404b60" }
                }
                Text {
                    id: sample
                    objectName: "live-subtitle-sample"
                    anchors.centerIn: parent
                    width: parent.width - 32
                    text: qsTr("字幕预览")
                    color: root.subtitleColor
                    font.family: "Microsoft YaHei UI"
                    font.pixelSize: Math.round(root.subtitleSize * 24 / 22)
                    style: (veyra.preferences.subtitleOutline ?? 2) > 0 ? Text.Outline : Text.Normal
                    styleColor: "#c0000000"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
            VRow {
                label: qsTr("字号")
                value: root.subtitleSize + " px"
                VSlider {
                    objectName: "live-subtitle-size"
                    from: 16; to: 56; stepSize: 1
                    value: root.subtitleSize
                    valueFromModel: true
                    onMoved: value => veyra.setPreference("liveSubtitleSize", Math.round(value))
                }
            }
            VRow {
                label: qsTr("文字颜色")
                RowLayout {
                    Rectangle {
                        width: 18; height: 18; radius: 4
                        color: root.subtitleColor
                        border.width: 1
                        border.color: Theme.stroke2
                    }
                    VButton {
                        objectName: "live-subtitle-color"
                        text: root.subtitleColor.toString().toUpperCase()
                        onClicked: root.editingColor = !root.editingColor
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.editingColor
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: ["#ffffff", "#ffe05c", "#8cf798", "#6edfff", "#ff9bcb", "#ff866e", "#000000"]
                        delegate: Rectangle {
                            required property string modelData
                            width: 28; height: 28; radius: 4
                            color: modelData
                            border.color: Theme.t2
                            TapHandler { onTapped: veyra.setPreference("liveSubtitleColor", modelData) }
                        }
                    }
                }
                Repeater {
                    model: [qsTr("红"), qsTr("绿"), qsTr("蓝")]
                    delegate: VRow {
                        required property int index
                        required property string modelData
                        id: channelRow
                        label: modelData
                        readonly property int level: Math.round([root.subtitleColor.r, root.subtitleColor.g, root.subtitleColor.b][index] * 255)
                        value: String(level)
                        VSlider {
                            objectName: "live-subtitle-rgb-" + channelRow.index
                            from: 0; to: 255; stepSize: 1
                            value: channelRow.level
                            valueFromModel: true
                            onMoved: n => root.setChannel(channelRow.index, n)
                        }
                    }
                }
            }
            VRow {
                label: qsTr("译文显示位置")
                VSelect {
                    objectName: "live-subtitle-position"
                    options: root.positionOptions
                    value: options[root.positionMode].label
                    onPicked: id => veyra.setPreference("liveSubtitlePosition", Number(id))
                }
            }
            VRow {
                visible: root.positionMode === 1
                label: qsTr("水平位置")
                value: root.positionX + "%"
                VSlider {
                    objectName: "live-subtitle-x"
                    from: 0; to: 100; stepSize: 1
                    valueFromModel: true
                    value: root.positionX
                    onMoved: n => veyra.setPreference("liveSubtitleX", Math.round(n))
                }
            }
            VRow {
                visible: root.positionMode === 1
                label: qsTr("垂直位置")
                value: root.positionY + "%"
                VSlider {
                    objectName: "live-subtitle-y"
                    from: 0; to: 100; stepSize: 1
                    valueFromModel: true
                    value: root.positionY
                    onMoved: n => veyra.setPreference("liveSubtitleY", Math.round(n))
                }
            }
            VRow {
                label: qsTr("阴影距离")
                value: root.subtitleShadow + " px"
                VSlider {
                    objectName: "live-subtitle-shadow"
                    from: 0; to: 8; stepSize: 1
                    value: root.subtitleShadow
                    valueFromModel: true
                    onMoved: value => veyra.setPreference("liveSubtitleShadow", Math.round(value))
                }
            }
            VRow {
                label: qsTr("译文行数上限")
                VSelect {
                    options: root.subtitleLineOptions
                    value: String(root.subtitleLines)
                    onPicked: id => veyra.setPreference("liveSubtitleLines", Number(id))
                }
            }
            VButton {
                objectName: "live-subtitle-reset"
                Layout.alignment: Qt.AlignRight
                text: qsTr("恢复默认")
                ghost: true
                onClicked: {
                    veyra.setPreference("liveSubtitlePosition", 0)
                    veyra.setPreference("liveSubtitleX", 50)
                    veyra.setPreference("liveSubtitleY", 20)
                    veyra.setPreference("liveSubtitleSize", 0)
                    veyra.setPreference("liveSubtitleColor", "#ffffff")
                    veyra.setPreference("liveSubtitleShadow", -1)
                    veyra.setPreference("liveSubtitleLines", 0)
                }
            }
        }
    }
}
