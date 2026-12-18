// SPDX-License-Identifier: GPL-3.0-only
#include "ElevenLabsVoice.h"

#include "veyra/Log.h"

#include <windows.h>
#include <mmreg.h>
#include <wincred.h>
#include <winhttp.h>

#include <algorithm>
#include <format>
#include <optional>
#include <vector>

namespace veyra::ui::elevenlabs {
namespace {
constexpr auto credentialTarget = L"Veyra/ElevenLabs";
constexpr int sampleRate = 22050;

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(std::max(size, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::string jsonString(const std::string& text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': case '\r': case '\t': out += ' '; break;
        default:
            if (c < 0x20) out += std::format("\\u{:04x}", unsigned(c));
            else out += char(c);
        }
    }
    return out + '"';
}

// voice_ids are short alphanumeric tokens; anything else never reaches a URL.
bool validVoiceId(const std::wstring& id) {
    return !id.empty() && id.size() <= 64 &&
        std::ranges::all_of(id, [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); });
}

class Synth final : public SpeechSynth {
public:
    Synth(std::string key, std::wstring defaultVoice, std::shared_ptr<Usage> usage)
        : key_(std::move(key)), default_(std::move(defaultVoice)), usage_(std::move(usage)) {
        session_ = WinHttpOpen(L"Veyra", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (session_) {
            WinHttpSetTimeouts(session_, 5000, 5000, 8000, 8000);
            connection_ = WinHttpConnect(session_, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
        }
        voice_ = default_;
    }
    ~Synth() override {
        if (connection_) WinHttpCloseHandle(connection_);
        if (session_) WinHttpCloseHandle(session_);
    }
    bool setLanguage(const std::wstring& language) override {
        language_ = utf8(language.substr(0, language.find(L'-')));
        return connection_ && !key_.empty() && validVoiceId(default_);
    }
    bool setVoice(const std::wstring& key) override {
        const auto voice = parseVoiceKey(key, tune_);
        voice_ = validVoiceId(voice) ? voice : default_;
        return voice.empty() || voice_ == voice;
    }
    std::optional<SpeechAudio> synthesize(const std::wstring& text, double rate) override {
        std::optional<SpeechAudio> out;
        std::vector<uint8_t> pcm;
        stream(text, rate, false, [&](const uint8_t* data, size_t bytes) {
            if (pcm.size() + bytes > kMaxBytes) return false;
            pcm.insert(pcm.end(), data, data + bytes);
            return true;
        });
        if (pcm.size() >= 2) {
            pcm.resize(pcm.size() & ~size_t(1));
            out = SpeechAudio{format(), std::move(pcm)};
        }
        return out;
    }
    // The streaming endpoint sends audio while it is generated, so the first
    // words play after about one network round trip instead of the whole line.
    bool streams() const override { return true; }
    bool synthesizeStream(const std::wstring& text, double rate, const Chunk& chunk) override {
        const auto f = format();
        size_t total = 0;
        return stream(text, rate, true, [&](const uint8_t* data, size_t bytes) {
            total += bytes;
            return total <= kMaxBytes && chunk(f, data, bytes);
        }) && total > 0;
    }
private:
    static constexpr size_t kMaxBytes = 16u * 1024 * 1024;
    // 16-bit mono PCM at the requested rate.
    static std::vector<uint8_t> format() {
        WAVEFORMATEX f{};
        f.wFormatTag = WAVE_FORMAT_PCM;
        f.nChannels = 1;
        f.nSamplesPerSec = sampleRate;
        f.wBitsPerSample = 16;
        f.nBlockAlign = 2;
        f.nAvgBytesPerSec = sampleRate * 2;
        const auto* raw = reinterpret_cast<const uint8_t*>(&f);
        return {raw, raw + sizeof(f)};
    }
    // Sends the line and hands each piece of the answer to piece as it arrives
    // (false from piece stops reading). False when the request failed.
    template <class Piece>
    bool stream(const std::wstring& text, double rate, bool live, Piece&& piece) {
        if (!connection_ || !validVoiceId(voice_)) return false;
        const auto path = L"/v1/text-to-speech/" + voice_ + (live ? L"/stream" : L"") + L"?output_format=pcm_22050";
        HINTERNET request = WinHttpOpenRequest(connection_, L"POST", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) return false;
        // speed is limited to 0.7..1.2 by the service; stability and style only when tuned.
        std::string settings = std::format(R"("speed":{:.2f})", std::clamp(rate * tune_.rate, 0.7, 1.2));
        if (tune_.stability >= 0) settings += std::format(R"(,"stability":{:.2f})", tune_.stability);
        if (tune_.style >= 0) settings += std::format(R"(,"style":{:.2f})", tune_.style);
        const auto body = std::format(R"({{"text":{},"model_id":"{}","language_code":{},"voice_settings":{{{}}}}})",
            jsonString(utf8(text)), model, jsonString(language_), settings);
        const auto headers = std::wstring(L"Content-Type: application/json\r\nAccept: audio/pcm\r\nxi-api-key: ") +
            std::wstring(key_.begin(), key_.end());
        bool ok = false;
        if (WinHttpSendRequest(request, headers.c_str(), DWORD(-1), const_cast<char*>(body.data()), DWORD(body.size()),
                               DWORD(body.size()), 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0, size = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &status, &size, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                ok = true;
                // Accepted: the service bills the line now, even if it is cut short.
                if (usage_) {
                    usage_->characters += int64_t(text.size());
                    ++usage_->lines;
                }
                std::vector<uint8_t> buffer;
                for (DWORD available = 0; WinHttpQueryDataAvailable(request, &available) && available;) {
                    buffer.resize(available);
                    DWORD read = 0;
                    if (!WinHttpReadData(request, buffer.data(), available, &read) || !read) break;
                    if (!piece(buffer.data(), size_t(read))) break;
                }
            } else {
                // The body may echo request details; log the status only.
                log::warn("live-voice", std::format("elevenlabs http={}", status));
            }
        } else {
            log::warn("live-voice", std::format("elevenlabs request failed win32={}", GetLastError()));
        }
        WinHttpCloseHandle(request);
        return ok;
    }
    std::string key_, language_ = "fr";
    std::wstring default_, voice_;
    VoiceTune tune_;
    std::shared_ptr<Usage> usage_;
    HINTERNET session_ = nullptr, connection_ = nullptr;
};
} // namespace

std::unique_ptr<SpeechSynth> makeSynth(std::string key, std::wstring defaultVoice, std::shared_ptr<Usage> usage) {
    return std::make_unique<Synth>(std::move(key), std::move(defaultVoice), std::move(usage));
}

std::string loadKey() {
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(credentialTarget, CRED_TYPE_GENERIC, 0, &credential)) return {};
    std::string key(reinterpret_cast<const char*>(credential->CredentialBlob), credential->CredentialBlobSize);
    CredFree(credential);
    return key;
}

bool saveKey(const std::string& key) {
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<LPWSTR>(credentialTarget);
    credential.CredentialBlobSize = DWORD(key.size());
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(key.data()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = const_cast<LPWSTR>(L"api-key");
    return CredWriteW(&credential, 0) != FALSE;
}

void forgetKey() { CredDeleteW(credentialTarget, CRED_TYPE_GENERIC, 0); }

}
