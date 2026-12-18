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
    dialogWidth: 860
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
        {id: "pt-BR", label: "Português (Brasil)"}, {id: "ru", label: "Русский"}, {id: "tr", label: "Türkçe"},
        {id: "it", label: "Italiano"}, {id: "ar", label: "العربية"},
        {id: "th", label: "ไทย"}, {id: "vi", label: "Tiếng Việt"}
    ]
    readonly property var sourceLanguages: provider === 2 ? languages :
        [{id: "", label: qsTr("自动识别原文") }].concat(languages)
    function languageLabel(options, value) {
        return options.find(option => option.id === value)?.label || value
    }
    readonly property bool elevenEngine: translation !== null && translation.voiceEngine === 2
    // Voice pickers of the characters tab: filtered by language and gender.
    // "target" = the target language (all languages when no voice has it).
    property string voiceLanguageFilter: "target"
    property int voiceGenderFilter: 0
    readonly property string targetPrimary: translation ? String(translation.targetLanguage).split("-")[0].toLowerCase() : ""
    readonly property bool piperEngine: translation !== null && translation.voiceEngine === 1
    // The voice list of the engine in use; the C++ lists leave the default entry's label to us.
    readonly property var allVoiceChoices: elevenEngine ? elevenChoices
        : (chars ? (piperEngine ? chars.piperVoices : chars.windowsVoices) : [])
            .map(v => v.id === "" ? Object.assign({}, v, {label: qsTr("默认")}) : v)
    function languageName(code) {
        const known = root.languages.find(l => l.id.split("-")[0].toLowerCase() === code)
        return known ? known.label : code.toUpperCase()
    }
    readonly property var voiceLanguageOptions: {
        const codes = []
        for (const v of allVoiceChoices)
            for (const c of (v.languages || []))
                if (codes.indexOf(c) < 0) codes.push(c)
        codes.sort((a, b) => languageName(a).localeCompare(languageName(b)))
        return [{id: "target", label: qsTr("目标语言（%1）").arg(languageName(targetPrimary))},
                {id: "", label: qsTr("所有语言")}].concat(codes.map(c => ({id: c, label: languageName(c)})))
    }
    readonly property var voiceGenderOptions: [{id: "0", label: qsTr("男女都显示")}, {id: "1", label: "\u2642 " + qsTr("男声")},
                                               {id: "2", label: "\u2640 " + qsTr("女声")}]
    // The filters shown inside each character's voice list.
    readonly property var voiceMenuFilters: [
        {id: "language", value: voiceLanguageFilter, options: voiceLanguageOptions},
        {id: "gender", value: String(voiceGenderFilter), options: voiceGenderOptions}
    ]
    // Piper runs while this dialog is open, so its voices load in the background.
    readonly property bool piperWarm: shown && piperEngine
    onPiperWarmChanged: if (translation) translation.setVoicesWarm(piperWarm)
    function voicesFor(language) {
        return allVoiceChoices.filter(v => v.id === "" || (
            (language === "" || (v.languages || []).indexOf(language) >= 0) &&
            (voiceGenderFilter === 0 || v.gender === voiceGenderFilter)))
    }
    readonly property var filteredVoiceChoices: {
        const language = voiceLanguageFilter === "target" ? targetPrimary : voiceLanguageFilter
        const list = voicesFor(language)
        // ElevenLabs voices often list no language: the target filter then shows them all.
        const shown = list.length <= 1 && voiceLanguageFilter === "target" ? voicesFor("") : list
        return withBadges(shown)
    }
    // Badges: the voice's region ("fr-FR" -> FR, "en" -> EN) and ♂ / ♀ when its gender is known.
    function withBadges(list) {
        return list.map(v => {
            const tags = []
            const locale = String(v.locale || "")
            if (locale.length) tags.push({text: (locale.split("-")[1] || locale).toUpperCase(), kind: ""})
            if (v.gender === 1) tags.push({text: "\u2642", kind: "exp"})
            else if (v.gender === 2) tags.push({text: "\u2640", kind: "acc"})
            // A Piper voice whose model is loading now gets a spinner.
            const busy = v.model !== undefined && piperEngine && translation !== null
                && (v.model < 0 ? !translation.piperReady && translation.piperLoading === -2 && piperWarm
                                : translation.piperLoading === v.model)
            return tags.length || busy ? Object.assign({}, v, {tags: tags, busy: busy}) : v
        })
    }
    // The game's subtitles are already translated: only read them aloud, one voice per "Name:".
    readonly property bool voiceOnly: screenSource && translation !== null && translation.voiceOnly === true
    readonly property bool charactersAvailable: useVeyraAudio || voiceOnly
    readonly property bool charactersReady: chars !== null && chars.enabled &&
        ((chars.modelInstalled && useVeyraAudio) || voiceOnly)

    DialogGroup {
        // Room under the dialog title.
        Layout.topMargin: 8
        VRow {
            label: qsTr("启用实时翻译")
            hintBelow: true
            // One switch for all of it; the tabs below say what each part does.
            hint: !root.supported
                ? (root.screenSource ? qsTr("画面文字识别需要 Windows 10 或更新版本")
                                     : qsTr("实时翻译需要 Windows 11 22H2 或更新版本"))
                : root.voiceOnly ? qsTr("开启后用每个角色的语音朗读游戏字幕（不翻译）。")
                : qsTr("开启后按下面各页的设置进行翻译、生成语音并显示字幕。")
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
        spacing: 10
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
                objectName: "live-translation-voice-only"
                visible: root.supported && root.screenSource
                label: qsTr("只朗读游戏字幕")
                hintBelow: true
                hint: qsTr("游戏字幕已经是你的语言时开启：不翻译、不显示译文，只把字幕读出来。行首的“名字：”决定角色的语音。")
                VSwitch {
                    checked: root.voiceOnly
                    onToggled: value => { root.translation.voiceOnly = value }
                }
            }
            VRow {
                objectName: "live-translation-read-names"
                visible: root.supported && root.voiceOnly
                label: qsTr("朗读角色名字")
                hintBelow: true
                hint: qsTr("关闭时，“Jason：快走！”只读“快走！”，并使用 Jason 的语音。")
                VSwitch {
                    checked: root.translation !== null && root.translation.readNames === true
                    onToggled: value => { root.translation.readNames = value }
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
                hint: (root.region === 0 || root.region === 2
                    ? qsTr("只读取这一部分画面，并只保留居中的字幕，忽略两侧的界面文字。")
                    : qsTr("只读取这一部分画面。区域越小，识别越快、越准确。"))
                    + (veyra.hasSource ? "" : qsTr(" 先打开画面（采集卡、PS5…），才能在画面上调整区域。"))
                RowLayout {
                    spacing: 8
                    VSelect {
                        objectName: "live-translation-region"
                        implicitWidth: 170
                        options: root.regions
                        value: root.regions[Math.max(0, Math.min(root.regions.length - 1, root.region))].label
                        onPicked: id => {
                            root.translation.screenRegion = Number(id)
                            // A custom area is drawn on the picture.
                            if (Number(id) === 4 && veyra.hasSource) dialogHost.startTextRegion()
                        }
                    }
                    VButton {
                        objectName: "live-translation-region-edit"
                        text: qsTr("在画面上调整")
                        enabled: veyra.hasSource
                        tip: qsTr("在画面上显示半透明的框，拖动它或它的边角")
                        onClicked: dialogHost.startTextRegion()
                    }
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
        spacing: 10
        Layout.topMargin: 10
        visible: root.page === 1 && root.supported
        DialogNote {
            visible: root.voiceOnly
            text: qsTr("已开启“只朗读游戏字幕”：不会翻译。画面文字按下面的“目标语言”识别。")
        }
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
        spacing: 10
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
                objectName: "live-translation-piper-voices"
                visible: root.supported && root.translation && root.translation.voiceEnabled
                    && root.translation.voiceEngine === 1 && root.translation.piperInstalled
                label: root.translation && root.translation.piperVoicesInstalled ? qsTr("更多 Piper 语音已就绪")
                                                                                  : qsTr("更多 Piper 语音")
                hintBelow: true
                hint: (root.translation && root.translation.piperVoicesStatus.length > 0
                        ? root.translation.piperVoicesStatus + " · " : "")
                    + qsTr("Jessica、Pierre（UPMC · CC BY-SA 4.0）、Gilles（CC0）、Tom（AGPL-3.0）· 法语 · 本机运行")
                    + qsTr(" · 首次下载 %1 MB").arg(root.translation ? Math.ceil(root.translation.piperVoicesBytes / 1000000) : 0)
                VButton {
                    objectName: "live-translation-piper-voices-download"
                    text: root.translation && root.translation.piperVoicesDownloading ? qsTr("取消下载") : qsTr("下载语音")
                    enabled: root.translation && (!root.translation.piperVoicesInstalled || root.translation.piperVoicesDownloading)
                    onClicked: {
                        if (root.translation.piperVoicesDownloading) root.translation.cancelPiperVoicesDownload()
                        else root.translation.downloadPiperVoices()
                    }
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: root.translation !== null && root.translation.voiceEnabled && root.translation.piperVoicesDownloading
                value: root.translation ? root.translation.piperVoicesProgress : 0
            }
            VRow {
                objectName: "live-translation-piper-more"
                visible: root.supported && root.translation && root.translation.voiceEnabled
                    && root.translation.voiceEngine === 1 && root.translation.piperInstalled
                label: root.translation && root.translation.piperMoreInstalled ? qsTr("Tjiho 语音已就绪")
                                                                                : qsTr("Tjiho 语音")
                hintBelow: true
                hint: (root.translation && root.translation.piperMoreStatus.length > 0
                        ? root.translation.piperMoreStatus + " · " : "")
                    + qsTr("Tjiho 1、2：同一男声的两种训练（AGPL-3.0）· 法语 · 本机运行")
                    + qsTr(" · 首次下载 %1 MB").arg(root.translation ? Math.ceil(root.translation.piperMoreBytes / 1000000) : 0)
                VButton {
                    objectName: "live-translation-piper-more-download"
                    text: root.translation && root.translation.piperMoreDownloading ? qsTr("取消下载") : qsTr("下载语音")
                    enabled: root.translation && (!root.translation.piperMoreInstalled || root.translation.piperMoreDownloading)
                    onClicked: {
                        if (root.translation.piperMoreDownloading) root.translation.cancelPiperMoreDownload()
                        else root.translation.downloadPiperMore()
                    }
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: root.translation !== null && root.translation.voiceEnabled && root.translation.piperMoreDownloading
                value: root.translation ? root.translation.piperMoreProgress : 0
            }
            VRow {
                objectName: "live-translation-voice-interrupt"
                visible: root.supported && root.screenSource && root.translation && root.translation.voiceEnabled
                label: qsTr("新字幕出现时打断朗读")
                hintBelow: true
                hint: qsTr("对白很快时，新的一行会切断还没读完的上一行，语音不会落后于画面。关闭时，语音会加快并跳过太晚的句子来追上画面。")
                VSwitch {
                    checked: root.translation !== null && root.translation.voiceInterrupt === true
                    onToggled: value => { root.translation.voiceInterrupt = value }
                }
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
                label: qsTr("统一各语音音量")
                hintBelow: true
                hint: qsTr("自动调整每句的音量，让克隆的声音和其他语音一样响。")
                VSwitch {
                    objectName: "live-translation-voice-normalize"
                    checked: root.translation ? root.translation.voiceNormalize : true
                    onToggled: value => { root.translation.voiceNormalize = value }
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
                        // Each voice can be heard from the list; the one playing shows stop.
                        options: !root.chars ? [] : root.withBadges(root.chars.elevenVoices).map(o =>
                            root.chars.previewRow === -1 && root.chars.previewVoiceId === o.id
                                ? Object.assign({}, o, {action: "stop", actionTip: qsTr("停止"), actionActive: true}) : o)
                        value: root.chars ? root.languageLabel(options, root.chars.elevenDefaultVoice) : ""
                        optionAction: "play"
                        optionActionTip: qsTr("用这个语音试听")
                        onOptionActionTriggered: id => root.chars.previewListVoice(id)
                        onPicked: id => { root.chars.elevenDefaultVoice = id }
                    }
                    VButton {
                        text: qsTr("刷新")
                        onClicked: root.chars.refreshElevenVoices()
                    }
                }
            }
            // The account's credits this billing period and what Veyra used of them.
            VRow {
                objectName: "live-translation-eleven-usage"
                visible: root.chars && root.chars.elevenKeySaved
                label: qsTr("ElevenLabs 用量")
                hintBelow: true
                hint: root.chars ? root.chars.elevenUsageDetail : ""
                RowLayout {
                    Text {
                        text: root.chars ? root.chars.elevenUsageText : ""
                        color: Theme.t1
                        font.family: Theme.fontUi
                        font.pixelSize: Theme.fsBody
                    }
                    VButton {
                        text: qsTr("刷新")
                        enabled: root.chars && !root.chars.elevenUsageBusy
                        onClicked: root.chars.refreshElevenUsage()
                    }
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: root.chars !== null && root.chars.elevenKeySaved && root.chars.elevenUsageFraction >= 0
                value: root.chars ? Math.max(0, root.chars.elevenUsageFraction) : 0
            }
        }
    }

    // --- Characters: one voice per speaker -------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        Layout.topMargin: 10
        visible: root.page === 3 && root.supported
        DialogNote {
            visible: !root.charactersAvailable
            text: qsTr("区分角色需要把字幕来源设为“Veyra 音频”，或在“画面文字”下开启“只朗读游戏字幕”。")
        }
        DialogNote {
            visible: root.charactersAvailable && !root.voiceOn
            text: qsTr("先在“朗读”页开启朗读译文，角色的语音才会被读出来。")
        }
        DialogSection { text: qsTr("角色语音"); visible: root.charactersAvailable }
        DialogGroup {
            visible: root.charactersAvailable
            VRow {
                objectName: "live-translation-characters"
                label: qsTr("不同角色使用不同语音")
                hintBelow: true
                hint: root.translation && root.translation.voiceEngine === 1
                    && !root.translation.piperVoicesInstalled
                    ? qsTr("Piper 默认只有一个法语语音：在“朗读”页下载更多 Piper 语音，或改用 Windows / ElevenLabs。")
                    : root.voiceOnly ? qsTr("按字幕行首的名字（例如“Jason：”）区分角色，再为每个名字选择语音。")
                    : qsTr("自动按声音区分说话人。点播放试听，给声音起名（例如 Jason），再选它的语音。")
                VSwitch {
                    checked: root.chars ? root.chars.enabled : false
                    onToggled: value => { root.chars.enabled = value }
                }
            }
            VRow {
                objectName: "live-translation-auto-voices"
                visible: root.chars !== null && root.chars.enabled
                label: qsTr("按性别自动分配语音")
                hintBelow: true
                hint: qsTr("根据名字、法语性数配合（例如“je suis prête”）以及 Veyra 音频中的音高推测男女，给每个角色分配一个还没人用的同性别语音。手动选的语音会保留。")
                VSwitch {
                    checked: root.chars ? root.chars.autoVoices : true
                    onToggled: value => { root.chars.autoVoices = value }
                }
            }
            VRow {
                objectName: "live-translation-auto-clone"
                visible: (root.useVeyraAudio || root.voiceOnly) && root.elevenEngine && root.chars !== null && root.chars.enabled
                label: qsTr("自动克隆角色声音（ElevenLabs）")
                hintBelow: true
                hint: qsTr("先用随机语音朗读；已命名的角色听到足够的对白后，把这些录音上传到 ElevenLabs 克隆其原声，之后用克隆的声音朗读。字幕模式下，带“名字：”的字幕显示期间会在后台录下 Veyra 播放的声音，无需切换到音频识别。录音会离开本机，只上传一次，不保存到磁盘。需要支持声音克隆的 ElevenLabs 套餐，并且只应克隆你有权使用的声音。")
                VSwitch {
                    checked: root.chars ? root.chars.autoClone : false
                    onToggled: value => { root.chars.autoClone = value }
                }
            }
            VRow {
                visible: (root.useVeyraAudio || root.voiceOnly) && root.elevenEngine && root.chars !== null && root.chars.enabled
                    && root.chars.autoClone
                label: qsTr("克隆前需要的对白")
                hintBelow: true
                hint: qsTr("%1 句").arg(root.chars ? root.chars.cloneAfter : 20)
                VSlider {
                    implicitWidth: 170
                    from: 5; to: 100
                    valueFromModel: true
                    value: root.chars ? root.chars.cloneAfter : 20
                    onMoved: value => { root.chars.cloneAfter = Math.round(value) }
                }
            }
            VRow {
                objectName: "live-translation-clone-seconds"
                visible: (root.useVeyraAudio || root.voiceOnly) && root.elevenEngine && root.chars !== null
                    && root.chars.enabled && root.chars.autoClone
                label: qsTr("克隆前需要的录音时长")
                hintBelow: true
                hint: qsTr("%1 分 %2 秒。录音越多（尤其是干净的对白），克隆越像原声；1–2 分钟通常就够了，每个角色最多保留 %3 分钟。")
                    .arg(Math.floor((root.chars ? root.chars.cloneSeconds : 120) / 60))
                    .arg(((root.chars ? root.chars.cloneSeconds : 120) % 60 < 10 ? "0" : "") + (root.chars ? root.chars.cloneSeconds : 120) % 60)
                    .arg(root.chars ? Math.round(root.chars.maxCloneSeconds / 60) : 5)
                VSlider {
                    implicitWidth: 170
                    from: 30; to: root.chars ? root.chars.maxCloneSeconds : 300
                    stepSize: 10
                    valueFromModel: true
                    value: root.chars ? root.chars.cloneSeconds : 120
                    onMoved: value => { root.chars.cloneSeconds = Math.round(value / 10) * 10 }
                }
            }
            VRow {
                visible: root.useVeyraAudio && root.chars && root.chars.enabled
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
                visible: root.useVeyraAudio && root.chars !== null && root.chars.enabled && root.chars.modelDownloading
                value: root.chars ? root.chars.modelProgress : 0
            }
            VRow {
                visible: root.useVeyraAudio && root.chars && root.chars.enabled && root.chars.modelInstalled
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
                : root.voiceOnly ? (root.chars.lastNew ? qsTr("最近一句：%1（新声音）").arg(root.chars.lastSpeaker)
                                                       : qsTr("最近一句：%1").arg(root.chars.lastSpeaker))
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
                text: root.voiceOnly
                    ? qsTr("还没有读到带名字的字幕。字幕行首出现“名字：”时，这个角色会出现在这里。")
                    : qsTr("还没有识别到声音。播放有对白的内容，每个新的声音都会出现在这里。")
                color: Theme.t3
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsBody
                wrapMode: Text.Wrap
            }
            Repeater {
                objectName: "live-translation-voices"
                model: root.charactersReady ? root.chars.voices : null
                delegate: ColumnLayout {
                    id: voiceRow
                    required property int index
                    required property string label
                    required property string name
                    required property bool named
                    required property int samples
                    required property string windowsVoice
                    required property string elevenVoice
                    required property string piperVoice
                    required property bool hasClip
                    required property real seconds
                    required property bool current
                    required property bool playing
                    required property string lastLine
                    required property int gender
                    required property int genderSet
                    required property real pitch
                    required property real rate
                    required property real stability
                    required property real style
                    required property real gain
                    required property string remixedVoice
                    required property int cloneState
                    required property int cloneClips
                    required property real cloneSeconds
                    readonly property bool canPlay: hasClip || lastLine.length > 0
                    readonly property bool tuned: Math.abs(pitch - 1) > 0.004 || Math.abs(rate - 1) > 0.004
                        || stability >= 0 || style >= 0 || Math.abs(gain - 1) > 0.004
                    property bool tuneOpen: false
                    function tune(p, r, s, st) { root.chars.setTune(index, p, r, s, st) }
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Layout.bottomMargin: 4
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        VButton {
                            objectName: "live-translation-voice-play-" + voiceRow.index
                            Layout.alignment: Qt.AlignTop
                            icon: true
                            readonly property bool previewing: root.chars.previewRow === voiceRow.index
                                && root.chars.previewVoiceId === ""
                            iconName: voiceRow.playing || previewing ? "stop" : "play"
                            tip: voiceRow.playing || previewing ? qsTr("停止")
                                : voiceRow.hasClip ? qsTr("试听这个声音") : qsTr("用选定的语音朗读最近一句")
                            opacity: enabled ? 1 : 0.4
                            onClicked: root.chars.playVoice(voiceRow.index)
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignTop
                            spacing: 2
                            DialogTextField {
                                Layout.fillWidth: true
                                placeholder: voiceRow.label + qsTr(" · 输入角色名")
                                text: voiceRow.name
                                onEdited: value => root.chars.renameVoice(voiceRow.index, value)
                            }
                            RowLayout {
                                Layout.fillWidth: true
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
                                           : voiceRow.lastLine.length > 0 ? " · « " + (voiceRow.lastLine.length > 48
                                                ? voiceRow.lastLine.slice(0, 47) + "…" : voiceRow.lastLine) + " »"
                                           : voiceRow.named ? qsTr(" · 再次说话后可试听") : "")
                                        + (!root.elevenEngine ? ""
                                           : voiceRow.cloneState === 2 ? qsTr(" · 正在克隆…")
                                           : voiceRow.cloneState === 3 ? qsTr(" · 已克隆原声")
                                           : voiceRow.cloneState === 5 ? qsTr(" · 已克隆，正在收集新录音 %1 / %2 秒")
                                                .arg(Math.round(voiceRow.cloneSeconds)).arg(root.chars.cloneSeconds)
                                           : voiceRow.cloneState === 4 ? qsTr(" · 克隆失败")
                                           : voiceRow.cloneState === 1 ? qsTr(" · 克隆录音 %1 句 / %2 秒")
                                                .arg(voiceRow.cloneClips).arg(Math.round(voiceRow.cloneSeconds)) : "")
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    color: voiceRow.current ? Theme.t2 : Theme.t3
                                    font.family: Theme.fontUi
                                    font.pixelSize: 11
                                }
                            }
                        }
                        RowLayout {
                            Layout.alignment: Qt.AlignTop
                            spacing: 4
                            VSelect {
                                implicitWidth: 200
                                singleLine: true
                                // The voice being tried shows a stop button instead of play.
                                options: root.chars.previewRow !== voiceRow.index ? root.filteredVoiceChoices
                                    : root.filteredVoiceChoices.map(o => o.id === root.chars.previewVoiceId
                                        ? Object.assign({}, o, {action: "stop", actionTip: qsTr("停止"), actionActive: true}) : o)
                                // The chosen voice keeps its name even when the filter hides it.
                                value: root.languageLabel(root.allVoiceChoices,
                                    root.elevenEngine ? voiceRow.elevenVoice
                                    : root.piperEngine ? voiceRow.piperVoice : voiceRow.windowsVoice)
                                menuFilters: root.voiceMenuFilters
                                onFilterPicked: (f, o) => {
                                    if (f === "language") root.voiceLanguageFilter = o
                                    else root.voiceGenderFilter = Number(o)
                                }
                                optionAction: "play"
                                optionActionTip: qsTr("用这个语音试听")
                                onOptionActionTriggered: id => root.chars.previewVoiceAs(voiceRow.index, id)
                                onPicked: id => {
                                    if (root.elevenEngine) root.chars.setElevenVoice(voiceRow.index, id)
                                    else if (root.piperEngine) root.chars.setPiperVoice(voiceRow.index, id)
                                    else root.chars.setWindowsVoice(voiceRow.index, id)
                                }
                            }
                            // Symbols only: blue ♂, pink ♀; the automatic guess says so beside its symbol.
                            VSelect {
                                id: genderSelect
                                objectName: "live-translation-voice-gender-" + voiceRow.index
                                // The same width on every row (wide enough for "Automatic ♂") so the columns line up.
                                implicitWidth: Math.ceil(autoMetrics.advanceWidth) + 48
                                readonly property string autoLabel: qsTr("自动") + (voiceRow.gender === 1 ? " ♂"
                                    : voiceRow.gender === 2 ? " ♀" : "")
                                TextMetrics {
                                    id: autoMetrics
                                    font.family: Theme.fontUi
                                    font.pixelSize: Theme.fsBody
                                    font.weight: Font.Medium
                                    text: qsTr("自动") + " ♂"
                                }
                                readonly property color maleColor: Theme.light ? "#2563EB" : "#60A5FA"
                                readonly property color femaleColor: Theme.light ? "#DB2777" : "#F472B6"
                                options: [{id: "0", label: autoLabel,
                                           textColor: voiceRow.gender === 1 ? maleColor : voiceRow.gender === 2 ? femaleColor : Theme.t3},
                                          {id: "1", label: "♂", textColor: maleColor},
                                          {id: "2", label: "♀", textColor: femaleColor}]
                                value: options[Math.max(0, Math.min(2, voiceRow.genderSet))].label
                                onPicked: id => root.chars.setGender(voiceRow.index, Number(id))
                            }
                        }
                        // Tuning, the clone actions, then delete, on one line.
                        RowLayout {
                            Layout.alignment: Qt.AlignTop
                            spacing: 4
                            VButton {
                                id: tuneButton
                                objectName: "live-translation-voice-tune-" + voiceRow.index
                                icon: true
                                ghost: !voiceRow.tuneOpen && !voiceRow.tuned
                                iconName: "sliders"
                                tip: qsTr("调整这个语音")
                                onClicked: voiceRow.tuneOpen = !voiceRow.tuneOpen
                            }
                            // Room for two clone actions on every row, so delete stays in one column.
                            Item {
                                visible: root.elevenEngine
                                implicitWidth: 2 * tuneButton.implicitWidth + 4
                                implicitHeight: cloneRow.implicitHeight
                                RowLayout {
                                    id: cloneRow
                                    spacing: 4
                                    VButton {
                                        objectName: "live-translation-voice-clone-" + voiceRow.index
                                        visible: root.elevenEngine && voiceRow.named && voiceRow.cloneState !== 3
                                            && (voiceRow.cloneState === 2 || voiceRow.cloneSeconds >= 10)
                                        icon: true
                                        ghost: true
                                        iconName: "wand"
                                        enabled: voiceRow.cloneState !== 2
                                        opacity: enabled ? 1 : 0.4
                                        tip: qsTr("现在用已听到的 %1 秒录音克隆这个角色的声音（上传到 ElevenLabs）")
                                                .arg(Math.round(voiceRow.cloneSeconds))
                                        onClicked: root.chars.cloneVoice(voiceRow.index)
                                    }
                                    VButton {
                                        objectName: "live-translation-voice-reclone-" + voiceRow.index
                                        visible: root.elevenEngine && (voiceRow.cloneState === 3 || voiceRow.cloneState === 5)
                                        icon: true
                                        ghost: voiceRow.cloneState !== 5
                                        iconName: "refresh"
                                        tip: voiceRow.cloneState === 5
                                            ? qsTr("取消重新克隆（继续使用现在的克隆声音）")
                                            : qsTr("用更多录音重新克隆：收集 %1 秒新录音后替换现在的克隆声音").arg(root.chars.cloneSeconds)
                                        onClicked: root.chars.recloneVoice(voiceRow.index)
                                    }
                                    VButton {
                                        objectName: "live-translation-voice-unclone-" + voiceRow.index
                                        visible: root.elevenEngine && (voiceRow.cloneState === 3 || voiceRow.cloneState === 5)
                                        icon: true
                                        ghost: true
                                        iconName: "unlink"
                                        tip: qsTr("删除克隆的声音（同时从 ElevenLabs 账户删除）")
                                        onClicked: root.chars.forgetClone(voiceRow.index)
                                    }
                                }
                            }
                            VButton {
                                icon: true
                                ghost: true
                                iconName: "trash"
                                tip: qsTr("删除")
                                onClicked: root.chars.removeVoice(voiceRow.index)
                            }
                        }
                    }
                    // Tuning: the same voice can sound like several characters.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.leftMargin: 40
                        visible: voiceRow.tuneOpen
                        implicitHeight: tuneColumn.implicitHeight + 16
                        radius: 8
                        color: Theme.card
                        border.color: Theme.stroke
                        ColumnLayout {
                            id: tuneColumn
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 0
                            VRow {
                                visible: !root.elevenEngine
                                label: qsTr("音调")
                                tip: qsTr("让声音更低沉或更尖细。Windows 语音只改变音高；本机 Piper 语音会同时改变音色（像放慢或加快录音），同一个语音因此可以听起来像另一个人。")
                                hint: qsTr("%1%").arg(Math.round(voiceRow.pitch * 100))
                                VSlider {
                                    implicitWidth: 170
                                    from: 0.5; to: 1.5; inputScale: 100
                                    valueFromModel: true
                                    value: voiceRow.pitch
                                    onMoved: value => voiceRow.tune(value, voiceRow.rate, voiceRow.stability, voiceRow.style)
                                }
                            }
                            VRow {
                                label: qsTr("语速")
                                tip: qsTr("朗读速度。台词积压时还会自动稍微加快，以跟上对话。")
                                hint: qsTr("%1%").arg(Math.round(voiceRow.rate * 100))
                                VSlider {
                                    implicitWidth: 170
                                    from: 0.7; to: 1.5; inputScale: 100
                                    valueFromModel: true
                                    value: voiceRow.rate
                                    onMoved: value => voiceRow.tune(voiceRow.pitch, value, voiceRow.stability, voiceRow.style)
                                }
                            }
                            VRow {
                                visible: root.elevenEngine
                                label: qsTr("稳定性")
                                tip: qsTr("ElevenLabs：低 = 语气更多变、更有表现力；高 = 更平稳一致。未调整时使用语音自身的设置。")
                                hint: voiceRow.stability < 0 ? qsTr("语音默认") : qsTr("低 = 更有表现力，高 = 更平稳")
                                VSlider {
                                    implicitWidth: 170
                                    from: 0; to: 1; inputScale: 100
                                    valueFromModel: true
                                    value: voiceRow.stability < 0 ? 0.5 : voiceRow.stability
                                    onMoved: value => voiceRow.tune(voiceRow.pitch, voiceRow.rate, value, voiceRow.style)
                                }
                            }
                            VRow {
                                visible: root.elevenEngine
                                label: qsTr("风格夸张度")
                                tip: qsTr("ElevenLabs：放大这个语音原有的说话风格。越高越夸张，但生成更慢。")
                                hint: voiceRow.style < 0 ? qsTr("语音默认") : qsTr("越高越夸张，但更慢")
                                VSlider {
                                    implicitWidth: 170
                                    from: 0; to: 1; inputScale: 100
                                    valueFromModel: true
                                    value: voiceRow.style < 0 ? 0 : voiceRow.style
                                    onMoved: value => voiceRow.tune(voiceRow.pitch, voiceRow.rate, voiceRow.stability, value)
                                }
                            }
                            // Loudness of this character only, on top of the voice volume.
                            VRow {
                                label: qsTr("音量")
                                tip: qsTr("只调整这个角色的音量，叠加在语音总音量之上。超过 100% 会放大声音，过高可能失真。")
                                hint: qsTr("%1%").arg(Math.round(voiceRow.gain * 100))
                                VSlider {
                                    objectName: "live-translation-voice-gain-" + voiceRow.index
                                    implicitWidth: 170
                                    from: 0; to: 5; inputScale: 100
                                    defaultValue: 1
                                    valueFromModel: true
                                    value: voiceRow.gain
                                    onMoved: value => root.chars.setGain(voiceRow.index, value)
                                }
                            }
                            // ElevenLabs: another accent for a cloned voice (Voice Remixing).
                            VRow {
                                id: accentRow
                                readonly property bool remixing: root.chars.remixRow === voiceRow.index
                                visible: root.elevenEngine && (voiceRow.cloneState === 3 || voiceRow.cloneState === 5
                                                               || voiceRow.remixedVoice.length > 0)
                                label: qsTr("口音")
                                tip: qsTr("用 ElevenLabs 语音重混，按描述生成这个克隆声音的新版本（同样的音色，不同的口音）。试听后选一个保存为新语音；会消耗少量额度，朗读时不增加延迟。")
                                hintBelow: true
                                hint: qsTr("描述想要的口音（英文效果最好）")
                                RowLayout {
                                    spacing: 6
                                    DialogTextField {
                                        id: accentField
                                        implicitWidth: 260
                                        text: root.chars.defaultAccent
                                    }
                                    VButton {
                                        objectName: "live-translation-voice-accent-" + voiceRow.index
                                        text: accentRow.remixing && root.chars.remixBusy ? qsTr("生成中…") : qsTr("更换口音")
                                        enabled: !root.chars.remixBusy && accentField.text.trim().length > 0
                                        opacity: enabled ? 1 : 0.5
                                        onClicked: root.chars.remixAccent(voiceRow.index, accentField.text)
                                    }
                                }
                            }
                            // The versions made: hear each, keep one.
                            ColumnLayout {
                                visible: accentRow.visible && accentRow.remixing && root.chars.remixPreviews.length > 0
                                Layout.fillWidth: true
                                Layout.bottomMargin: 4
                                spacing: 4
                                Repeater {
                                    model: accentRow.remixing ? root.chars.remixPreviews : []
                                    RowLayout {
                                        id: versionRow
                                        required property int index
                                        required property var modelData
                                        Layout.fillWidth: true
                                        spacing: 8
                                        VButton {
                                            icon: true
                                            iconName: root.chars.remixPlaying === versionRow.index ? "stop" : "play"
                                            tip: root.chars.remixPlaying === versionRow.index ? qsTr("停止") : qsTr("试听")
                                            onClicked: root.chars.playRemixPreview(versionRow.index)
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: qsTr("版本 %1 · %2 秒").arg(versionRow.index + 1).arg(versionRow.modelData.seconds.toFixed(1))
                                            color: Theme.t2
                                            font.family: Theme.fontUi
                                            font.pixelSize: Theme.fsBody
                                        }
                                        VButton {
                                            text: qsTr("使用这个")
                                            enabled: !root.chars.remixBusy
                                            onClicked: root.chars.useRemixPreview(versionRow.index)
                                        }
                                    }
                                }
                                VButton {
                                    text: qsTr("取消")
                                    ghost: true
                                    onClicked: root.chars.cancelRemix()
                                }
                            }
                            RowLayout {
                                Layout.topMargin: 6
                                spacing: 8
                                VButton {
                                    iconName: "wand"
                                    text: qsTr("随机变化")
                                    tip: qsTr("随机改变音调和语速，让这个角色和别人不一样")
                                    onClicked: voiceRow.tune(root.elevenEngine ? voiceRow.pitch : 0.78 + Math.random() * 0.44,
                                                             0.9 + Math.random() * 0.2, voiceRow.stability, voiceRow.style)
                                }
                                VButton {
                                    text: qsTr("恢复默认")
                                    onClicked: { voiceRow.tune(1, 1, -1, -1); root.chars.setGain(voiceRow.index, 1) }
                                }
                                VButton {
                                    text: qsTr("试听")
                                    tip: qsTr("用调整后的语音朗读最近一句")
                                    onClicked: root.chars.previewVoice(voiceRow.index)
                                }
                            }
                        }
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.topMargin: 6
            visible: root.charactersReady && root.chars.voiceCount > 0
            text: root.voiceOnly
                ? qsTr("角色按字幕里的名字保存，随时可以改它的语音。")
                : qsTr("只保存已命名的声音（只保存声纹，不保存录音）。给两个声音起同一个名字即可合并。")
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
        spacing: 10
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
