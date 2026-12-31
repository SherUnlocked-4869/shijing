#include "pch.h"
#include "MainWindow.h"

#include <wincodec.h>
#include <fstream>
#include <sstream>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Storage::Streams;
using namespace shijing::ui;

namespace {
std::string toUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}
bool readAllUtf8(const std::filesystem::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}
void writeAllUtf8(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}
bool writePngBgra(const std::wstring& path, std::uint32_t w, std::uint32_t h, std::uint32_t stride, const std::uint8_t* bytes) {
    try {
        winrt::com_ptr<IWICImagingFactory> factory;
        check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put())));
        winrt::com_ptr<IWICStream> stream;
        check_hresult(factory->CreateStream(stream.put()));
        check_hresult(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
        winrt::com_ptr<IWICBitmapEncoder> encoder;
        check_hresult(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
        check_hresult(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
        winrt::com_ptr<IWICBitmapFrameEncode> frame;
        winrt::com_ptr<IPropertyBag2> props;
        check_hresult(encoder->CreateNewFrame(frame.put(), props.put()));
        check_hresult(frame->Initialize(props.get()));
        check_hresult(frame->SetSize(w, h));
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        check_hresult(frame->SetPixelFormat(&fmt));
        check_hresult(frame->WritePixels(h, stride, stride * h, const_cast<BYTE*>(bytes)));
        check_hresult(frame->Commit());
        check_hresult(encoder->Commit());
        return true;
    } catch (...) {
        return false;
    }
}
} // namespace

void MainWindow::SetupAutomation() {
    if (options_.automationPipe.empty()) return;
    automationDir_ = options_.automationPipe;
    try {
        std::filesystem::create_directories(automationDir_);
    } catch (...) { return; }
    automationEnabled_ = true;
    automationTimer_ = dispatcher_.CreateTimer();
    automationTimer_.Interval(std::chrono::milliseconds(60));
    automationTimer_.IsRepeating(true);
    automationTimer_.Tick([this](auto&&, auto&&) { PollAutomation(); });
    automationTimer_.Start();
    WriteAutomationState();
}

void MainWindow::PollAutomation() {
    if (closed_ || !automationEnabled_) return;
    try {
        std::string raw;
        const auto cmdPath = std::filesystem::path(automationDir_) / L"cmd.txt";
        if (!readAllUtf8(cmdPath, raw) || raw.empty()) return;
        while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r')) raw.pop_back();
        const auto nl = raw.find('\n');
        if (nl == std::string::npos) return;
        int seq = 0;
        try { seq = std::stoi(raw.substr(0, nl)); } catch (...) { return; }
        if (seq <= automationLastSeq_) return;
        automationLastSeq_ = seq;
        std::wstring line = fromUtf8(raw.substr(nl + 1));
        while (!line.empty() && (line.back() == L'\n' || line.back() == L'\r')) line.pop_back();
        ExecuteAutomationCommand(seq, line);
    } catch (...) {}
}

void MainWindow::CompleteAutomationCommand(int seq, bool ok, const std::wstring& message, bool writeState) {
    if (!automationEnabled_ || closed_) return;
    try {
        if (writeState) WriteAutomationState();
        std::string ack = std::to_string(seq) + "\n" + (ok ? "OK" : "ERR") + "\n" + toUtf8(message) + "\n";
        writeAllUtf8(std::filesystem::path(automationDir_) / L"ack.txt", ack);
    } catch (...) {}
}

void MainWindow::WriteAutomationState() {
    if (!automationEnabled_) return;
    auto b = [](bool v) { return v ? L"1" : L"0"; };
    const shijing::FileEntry* sel = SelectedEntry();
    const shijing::FileEntry* pres = DisplayedEntry();
    std::wstring s;
    auto add = [&](const wchar_t* key, const std::wstring& value) { s += key; s += L"="; s += value; s += L"\n"; };
    add(L"version", L"0.1.0");
    add(L"mode", QuickLook() ? L"quick" : L"browser");
    add(L"grid", b(gridMode_));
    add(L"entries", std::to_wstring(entries_.size()));
    add(L"entriesComplete", b(entriesComplete_));
    add(L"selectedIndex", std::to_wstring(selectedIndex_));
    add(L"presentedIndex", std::to_wstring(presentedIndex_));
    add(L"hasFrame", b(hasCurrentFrame_));
    add(L"loadingTarget", b(loadingTarget_));
    add(L"loadingDetail", b(loadingDetail_));
    add(L"detailFailed", b(detailFailed_));
    add(L"refreshingFit", b(refreshingFit_));
    add(L"errorContext", std::to_wstring(static_cast<int>(errorContext_)));
    add(L"emptyKind", std::to_wstring(static_cast<int>(emptyKind_)));
    add(L"currentDir", currentDir_);
    add(L"selectedName", sel ? sel->name : L"");
    add(L"presentedName", pres ? pres->name : L"");
    add(L"title", std::wstring(Title().c_str()));
    add(L"loadingChipVisible", b(loadingChip_ && loadingChip_.Visibility() == Visibility::Visible));
    if (hasCurrentFrame_ && renderer_.hasFrame()) {
        const auto& m = renderer_.frame().meta;
        add(L"sourceW", std::to_wstring(m.sourceWidth));
        add(L"sourceH", std::to_wstring(m.sourceHeight));
        add(L"frameW", std::to_wstring(m.width));
        add(L"frameH", std::to_wstring(m.height));
        add(L"frameDecodeMs", std::to_wstring(renderer_.frame().decodeMs));
        add(L"frameOrientation", std::to_wstring(m.orientation));
        add(L"frameLimitedPreview", b(renderer_.frame().limitedPreview));
    }
    add(L"quality", std::to_wstring(gate_.shownQuality()));
    add(L"scale", std::to_wstring(viewport_.scale()));
    add(L"fitFactor", std::to_wstring(viewport_.hasImage() ? viewport_.fitFactor() : 0.0));
    add(L"fitMode", b(viewport_.fitMode()));
    add(L"offsetX", std::to_wstring(viewport_.x()));
    add(L"offsetY", std::to_wstring(viewport_.y()));
    add(L"imageW", std::to_wstring(viewport_.imageW()));
    add(L"imageH", std::to_wstring(viewport_.imageH()));
    add(L"viewportW", std::to_wstring(canvasPhysicalW_));
    add(L"viewportH", std::to_wstring(canvasPhysicalH_));
    add(L"compScaleX", std::to_wstring(canvasScaleX_));
    add(L"compScaleY", std::to_wstring(canvasScaleY_));
    add(L"rendererAttached", b(rendererAttached_));
    add(L"rendererFailed", b(rendererFailed_));
    add(L"rendererFrames", std::to_wstring(renderer_.renderCount()));
    add(L"rendererDrawMs", std::to_wstring(renderer_.lastDrawMs()));
    add(L"rendererPresentMs", std::to_wstring(renderer_.lastPresentMs()));
    add(L"gpuBytes", std::to_wstring(renderer_.gpuBytes()));
    add(L"prevEnabled", b(prevBtn_ && prevBtn_.IsEnabled()));
    add(L"nextEnabled", b(nextBtn_ && nextBtn_.IsEnabled()));
    add(L"decodeCompleted", std::to_wstring(decode_.completedCount()));
    add(L"decodeFailed", std::to_wstring(decode_.failedCount()));
    add(L"decodeCanceled", std::to_wstring(decode_.canceledCount()));
    add(L"decodePending", std::to_wstring(decode_.pendingCount()));
    add(L"storeReady", b(storeReady_));
    add(L"currentFolderId", std::to_wstring(currentFolderId_));
    add(L"favoriteCount", std::to_wstring(favorites_.size()));
    add(L"recentCount", std::to_wstring(recents_.size()));
    bool favCurrent = false;
    if (!currentDir_.empty()) {
        for (const auto& f : favorites_) {
            if (shijing::storage::LibraryStore::normalizePathKey(f.path) == shijing::storage::LibraryStore::normalizePathKey(currentDir_)) { favCurrent = true; break; }
        }
    }
    add(L"favoriteCurrent", b(favCurrent));
    add(L"theme", themeDark_ ? L"dark" : L"light");
    add(L"themeSetting", themeSetting_);
    add(L"background", backgroundSetting_);
    add(L"sidebarOpen", b(sidebarOpen_));
    add(L"sidebarOverlay", b(sidebarOverlay_));
    add(L"infoVisible", b(infoVisible_));
    add(L"quickBarVisible", b(quickBar_ && quickBar_.Visibility() == Visibility::Visible));
    add(L"fullscreen", b(fullscreen_));
    add(L"dialogOpen", b(IsDialogOpen()));
    add(L"lastPresentLatencyMs", std::to_wstring(lastPresentLatencyMs_));
    add(L"prefetchInFlight", std::to_wstring(prefetchInFlight_.size()));
    add(L"lastPresentCacheHit", b(lastPresentCacheHit_));
    add(L"firstFrameAtMs", std::to_wstring(firstFrameAtMs_));
    add(L"gridFocus", std::to_wstring(gridFocus_));
    add(L"gridColumns", std::to_wstring(grid_.columns()));
    add(L"stripVisible", b(stripHost_ && stripHost_.Visibility() == Visibility::Visible));
    add(L"bottomBarVisible", b(bottomBar_ && bottomBar_.Visibility() == Visibility::Visible));
    add(L"rootWidthDip", std::to_wstring(rootWidthDip_));
    add(L"rootHeightDip", std::to_wstring(rootHeightDip_));
    try {
        if (canvasHost_ && root_) {
            const auto p = canvasHost_.TransformToVisual(root_).TransformPoint(Point{ 0, 0 });
            add(L"canvasDipX", std::to_wstring(p.X));
            add(L"canvasDipY", std::to_wstring(p.Y));
            add(L"canvasDipW", std::to_wstring(canvasHost_.ActualWidth()));
            add(L"canvasDipH", std::to_wstring(canvasHost_.ActualHeight()));
        }
    } catch (...) {}
    add(L"frameCacheBytes", std::to_wstring(frameCacheBytes_));
    add(L"thumbCacheCount", std::to_wstring(thumbSources_.size()));
    try { writeAllUtf8(std::filesystem::path(automationDir_) / L"state.txt", toUtf8(s)); } catch (...) {}
}

void MainWindow::CaptureUiToPng(const std::wstring& path, std::function<void(bool)> done) {
    try {
        RenderTargetBitmap rtb;
        auto weak = get_weak();
        auto queue = dispatcher_;
        rtb.RenderAsync(root_).Completed([weak, queue, rtb, path, done](IAsyncAction const&, AsyncStatus status) mutable {
            if (status != AsyncStatus::Completed) {
                queue.TryEnqueue([weak, done]() { if (auto self = weak.get()) done(false); });
                return;
            }
            rtb.GetPixelsAsync().Completed([weak, queue, rtb, path, done](IAsyncOperation<IBuffer> const& op, AsyncStatus st) mutable {
                bool ok = false;
                try {
                    if (st == AsyncStatus::Completed) {
                        const auto buffer = op.GetResults();
                        const auto w = rtb.PixelWidth();
                        const auto h = rtb.PixelHeight();
                        DataReader reader = DataReader::FromBuffer(buffer);
                        std::vector<std::uint8_t> bytes(buffer.Length());
                        reader.ReadBytes(bytes);
                        if (w > 0 && h > 0 && bytes.size() >= static_cast<std::size_t>(w) * h * 4) {
                            ok = writePngBgra(path, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), w * 4, bytes.data());
                        }
                    }
                } catch (...) { ok = false; }
                queue.TryEnqueue([weak, done, ok]() { if (auto self = weak.get()) done(ok); });
            });
        });
    } catch (...) {
        done(false);
    }
}

void MainWindow::ExecuteAutomationCommand(int seq, const std::wstring& line) {
    const auto sp = line.find(L' ');
    const std::wstring cmd = sp == std::wstring::npos ? line : line.substr(0, sp);
    std::wstring arg = sp == std::wstring::npos ? L"" : line.substr(sp + 1);
    auto vk = [&](int code) { return static_cast<winrt::Windows::System::VirtualKey>(code); };
    try {
        if (cmd == L"state") { CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"key") {
            std::wistringstream iss(arg); int code = 0; iss >> code; std::wstring mod;
            bool ctrl = false, shift = false, alt = false;
            while (iss >> mod) { if (mod == L"ctrl") ctrl = true; else if (mod == L"shift") shift = true; else if (mod == L"alt") alt = true; }
            HandleKey(vk(code), ctrl, shift, alt);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"wheel") {
            std::wistringstream iss(arg); double delta = 0, dx = 0, dy = 0; iss >> delta >> dx >> dy;
            ZoomBy(std::pow(1.15, delta / 120.0), dx * canvasScaleX_, dy * canvasScaleY_);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"zoom") {
            const double pct = std::stod(arg); double px = 0, py = 0; CenterPhysical(px, py); ZoomTo(pct / 100.0, px, py);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"zoom_toggle") { double px = 0, py = 0; CenterPhysical(px, py); ToggleActualAt(px, py); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"zoom_fit") { ResetFit(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"select") { SelectIndex(std::stoi(arg), true); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"open_file") { OnFilesPicked({ arg }); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"open_folder") { OpenFolder(arg, true); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"toggle_grid") { SetGridMode(!gridMode_); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"toggle_info") { ToggleInfo(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"toggle_sidebar") { ToggleSidebar(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"favorite_toggle") { ToggleFavoriteCurrent(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"settings_open") { OpenSettings(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"dialog_close") { CloseDialog(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"refresh") { OnRefreshCommand(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"show_quickbar") { ShowQuickBar(false); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"set_theme") {
            const std::wstring v = arg;
            if (v != L"system" && v != L"light" && v != L"dark") { CompleteAutomationCommand(seq, false, L"bad theme"); return; }
            themeSetting_ = v;
            if (storeReady_) { std::string e; store_.setTheme(winrt::to_string(hstring(v)), &e); }
            try {
                if (v == L"light") root_.RequestedTheme(ElementTheme::Light);
                else if (v == L"dark") root_.RequestedTheme(ElementTheme::Dark);
                else root_.RequestedTheme(ElementTheme::Default);
            } catch (...) {}
            ApplyThemeToUi();
            if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_background") {
            const std::wstring v = arg;
            if (v != L"checkerboard" && v != L"white" && v != L"black") { CompleteAutomationCommand(seq, false, L"bad background"); return; }
            backgroundSetting_ = v;
            if (storeReady_) { std::string e; store_.setBackground(winrt::to_string(hstring(v)), &e); }
            if (hasCurrentFrame_) RenderCanvasNow();
            if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"clear_history") {
            if (!storeReady_) { CompleteAutomationCommand(seq, false, L"no storage"); return; }
            std::string err; std::int64_t epoch = 0;
            if (!store_.clearHistory(epochMs(), &epoch, &err)) { CompleteAutomationCommand(seq, false, L"clearHistory failed"); return; }
            settings_.historyEpoch = epoch; historyOperationEpoch_ = epoch; settings_.lastBrowserFolderId.reset(); currentFolderId_ = -1; folderVisitDone_ = false;
            RefreshSidebarData(); CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"resize") {
            std::wistringstream iss(arg); int w = 1160, h = 720; iss >> w >> h;
            try { AppWindow().Resize(winrt::Windows::Graphics::SizeInt32{ w, h }); } catch (...) {}
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"capture") {
            if (arg.empty()) { CompleteAutomationCommand(seq, false, L"missing capture path"); return; }
            CaptureUiToPng(arg, [this, seq](bool ok) { CompleteAutomationCommand(seq, ok, ok ? L"" : L"capture failed"); });
            return;
        }
        if (cmd == L"capture_canvas") {
            const bool ok = !arg.empty() && renderer_.saveSnapshotPng(arg);
            CompleteAutomationCommand(seq, ok, ok ? L"" : L"canvas snapshot failed");
            return;
        }
        if (cmd == L"quit") {
            CompleteAutomationCommand(seq, true, L"");
            auto weak = get_weak();
            dispatcher_.TryEnqueue([weak]() { if (auto self = weak.get()) self->Close(); });
            return;
        }
        CompleteAutomationCommand(seq, false, L"unknown command");
    } catch (const std::exception&) {
        CompleteAutomationCommand(seq, false, L"automation exception");
    } catch (...) {
        CompleteAutomationCommand(seq, false, L"automation error");
    }
}
