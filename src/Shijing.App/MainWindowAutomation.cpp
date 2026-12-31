#include "pch.h"
#include "MainWindow.h"

#include <wincodec.h>
#include <cmath>
#include <cwchar>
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
        add(L"currentFrameBytes", std::to_wstring(renderer_.frame().pixels.size()));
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
    add(L"rendererRecoverCount", std::to_wstring(renderer_.recoverCount()));
    add(L"rendererSimulatedLossCount", std::to_wstring(renderer_.simulatedLossCount()));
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
    {
        const auto prefetchStats = prefetchBudget_.stats();
        add(L"prefetchReservedBytes", std::to_wstring(prefetchStats.currentBytes));
        add(L"prefetchBudgetPeakBytes", std::to_wstring(prefetchStats.peakBytes));
        add(L"prefetchBudgetRejected", std::to_wstring(prefetchStats.rejectedReservations));
    }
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
    add(L"frameCacheBytes", std::to_wstring(frameCache_.bytes()));
    add(L"thumbCacheCount", std::to_wstring(thumbSources_.size()));
    {
        bool diskEnabled = false;
        bool diskReady = false;
        std::uint64_t diskBytes = 0, diskEntries = 0, diskMax = 0;
        shijing::cache::DiskThumbnailCache::Stats diskStats{};
        if (thumbDiskCache_) {
            diskReady = thumbDiskCache_->ready();
            diskEnabled = diskReady && thumbDiskCache_->enabled();
            diskBytes = thumbDiskCache_->usageBytes();
            diskEntries = thumbDiskCache_->entryCount();
            diskMax = thumbDiskCache_->maxBytes();
            diskStats = thumbDiskCache_->stats();
        }
        add(L"diskCacheEnabled", b(diskEnabled));
        add(L"diskCacheReady", b(diskReady));
        add(L"diskCacheBytes", std::to_wstring(diskBytes));
        add(L"diskCacheEntries", std::to_wstring(diskEntries));
        add(L"diskCacheMaxBytes", std::to_wstring(diskMax));
        add(L"diskCacheHits", std::to_wstring(diskStats.hits));
        add(L"diskCacheMisses", std::to_wstring(diskStats.misses));
        add(L"diskCachePuts", std::to_wstring(diskStats.puts));
        add(L"diskCacheEvictions", std::to_wstring(diskStats.evictions));
        add(L"diskCacheCorrupt", std::to_wstring(diskStats.corruptEntries));
        add(L"diskCacheStaleTemps", std::to_wstring(diskStats.staleTempsRemoved));
    }
    // ---------- M2/M3 扩展状态（只新增字段，旧字段名保持） ----------
    int favoriteOffline = 0;
    std::wstring favNames, favOrder, favIds;
    for (std::size_t i = 0; i < favorites_.size(); ++i) {
        const auto& f = favorites_[i];
        const std::wstring nm = f.alias.empty() ? fileNameOf(f.path) : f.alias;
        if (i) { favNames += L"|"; favOrder += L"|"; favIds += L"|"; }
        favNames += nm; favOrder += nm; favIds += std::to_wstring(f.id);
        if (!isDirectoryPath(f.path)) ++favoriteOffline;
    }
    add(L"favoriteNames", favNames);
    add(L"favoriteOrder", favOrder);
    add(L"favoriteIds", favIds);
    add(L"favoriteOfflineCount", std::to_wstring(favoriteOffline));
    add(L"currentFolderOnline", b(!currentDir_.empty() && isDirectoryPath(currentDir_)));
    add(L"sidebarWidth", std::to_wstring(sidebarWidthDip_));
    add(L"sidebarActualWidth", std::to_wstring(sidebarHost_ ? sidebarHost_.ActualWidth() : 0.0));
    add(L"sidebarGripVisible", b(sidebarGrip_ && sidebarGrip_.Visibility() == Visibility::Visible));
    add(L"refreshCount", std::to_wstring(refreshCount_));
    add(L"watcherRunning", b(watcher_.running()));
    add(L"historyEnabled", b(settings_.historyEnabled));
    add(L"historyEpoch", std::to_wstring(settings_.historyEpoch));
    const int topIdx = grid_.topAnchorIndex();
    add(L"gridVerticalOffset", std::to_wstring(grid_.verticalOffset()));
    add(L"gridTopIndex", std::to_wstring(topIdx));
    add(L"gridTopName", (topIdx >= 0 && topIdx < static_cast<int>(entries_.size())) ? entries_[static_cast<std::size_t>(topIdx)].name : L"");
    add(L"gridTopOffset", std::to_wstring(grid_.topAnchorOffsetDip()));
    add(L"gridVisibleCells", std::to_wstring(grid_.visibleCellCount()));
    add(L"gridCellCount", std::to_wstring(grid_.cellCount()));
    add(L"gridColumnWidthDip", std::to_wstring(grid_.targetColumnWidthDip()));
    add(L"gridMaxOffset", std::to_wstring(grid_.maxVerticalOffset()));
    add(L"gridFocusName", (gridFocus_ >= 0 && gridFocus_ < static_cast<int>(entries_.size())) ? entries_[static_cast<std::size_t>(gridFocus_)].name : L"");
    add(L"compactLayout", b(compactLayout_));
    add(L"modeToggleVisible", b(modeToggle_ && modeToggle_.Visibility() == Visibility::Visible));
    add(L"bottomSecondaryVisible", b(infoBtn_ && infoBtn_.Visibility() == Visibility::Visible));
    add(L"favoriteBtnVisible", b(favoriteBtn_ && favoriteBtn_.Visibility() == Visibility::Visible));
    add(L"moreBtnVisible", b(moreBtn_ && moreBtn_.Visibility() == Visibility::Visible));
    add(L"moreMenuOpen", b(moreMenuOpen_));
    add(L"navControlsVisible", b(prevBtn_ && prevBtn_.Visibility() == Visibility::Visible && nextBtn_ && nextBtn_.Visibility() == Visibility::Visible));
    add(L"zoomControlsVisible", b(zoomOutBtn_ && zoomOutBtn_.Visibility() == Visibility::Visible && zoomInBtn_ && zoomInBtn_.Visibility() == Visibility::Visible && zoomLabelBtn_ && zoomLabelBtn_.Visibility() == Visibility::Visible));
    add(L"sidebarToggleVisible", b(sidebarToggleBtn_ && sidebarToggleBtn_.Visibility() == Visibility::Visible));
    add(L"highContrast", b(highContrastActive_));
    add(L"effectiveTheme", highContrastActive_ ? L"highcontrast" : (themeDark_ ? L"dark" : L"light"));
    auto hexColor = [](winrt::Windows::UI::Color c) {
        wchar_t buf[16]{};
        swprintf_s(buf, L"%02X%02X%02X%02X", static_cast<unsigned>(c.A), static_cast<unsigned>(c.R), static_cast<unsigned>(c.G), static_cast<unsigned>(c.B));
        return std::wstring(buf);
    };
    add(L"palettePage", hexColor(palette_.page));
    add(L"palettePrimary", hexColor(palette_.primary));
    add(L"paletteAccent", hexColor(palette_.accent));
    add(L"paletteCanvas", hexColor(palette_.canvas));
    add(L"paletteSelected", hexColor(palette_.selected));
    add(L"paletteCheckerA", hexColor(palette_.checkerA));
    add(L"paletteCheckerB", hexColor(palette_.checkerB));
    add(L"focusedAutomationName", FocusedAutomationName());
    add(L"infoName", infoName_ ? std::wstring(infoName_.Text().c_str()) : L"");
    add(L"infoIndex", infoIndex_ ? std::wstring(infoIndex_.Text().c_str()) : L"");
    add(L"thumbPendingCount", std::to_wstring(thumbPending_.size()));
    add(L"enumCompleteMs", std::to_wstring(enumCompleteAtMs_));
    add(L"firstFrameAfterOpenMs", std::to_wstring((firstFrameAtMs_ > 0.0 && firstOpenAtMs_ > 0.0) ? firstFrameAtMs_ - firstOpenAtMs_ : -1.0));
    add(L"processToWindowActivatedMs", std::to_wstring(shijing::ui::processToWindowActivatedMs()));
    add(L"processToLoadedMs", std::to_wstring(processToLoadedMs_));
    add(L"processToFirstFrameMs", std::to_wstring(processToFirstFrameMs_));
    std::wstring hint = favEmptyHint_ ? std::wstring(favEmptyHint_.Text().c_str()) : L"";
    for (auto& ch : hint) { if (ch == L'\n' || ch == L'\r') ch = L' '; }
    add(L"sidebarHint", hint);
    add(L"idleTrimCount", std::to_wstring(idleTrimCount_));
    add(L"idleDelayMs", std::to_wstring(idleDelayMs_));
    add(L"lastIdleTrimMs", std::to_wstring(lastIdleTrimAtMs_));
    // ---------- M4 动画状态 ----------
    add(L"animated", b(animated_));
    add(L"animationLoaded", b(animationLoaded_));
    add(L"animationProbePending", b(animProbePending_));
    add(L"animationFrameCount", std::to_wstring(animationLoaded_ ? animInfo_.frameCount : 0));
    add(L"animationFrameIndex", std::to_wstring(animationLoaded_ ? static_cast<long long>(animationFrame_) : -1LL));
    add(L"animationPlaying", b(animationPlaying_));
    add(L"animationLoopCount", std::to_wstring(animationLoaded_ ? animInfo_.loopCount : 0));
    add(L"animationLoopsCompleted", std::to_wstring(animationLoopsCompleted_));
    add(L"animationFrameDurationMs", std::to_wstring(animationLoaded_ ? AnimationFrameDurationMs() : 0));
    std::wstring animFormat;
    if (animationLoaded_) {
        animFormat = animInfo_.format == shijing::ImageFormat::Png ? L"APNG" : shijing::formatDisplayName(animInfo_.format);
    }
    add(L"animationFormat", animFormat);
    add(L"animationDefaultImageParticipates", b(animationLoaded_ && animInfo_.defaultImageParticipates));
    add(L"animationFrameInFlight", b(animInFlight_));
    add(L"animationInFlightFrame", std::to_wstring(animInFlight_ ? static_cast<long long>(animInFlightFrame_) : -1LL));
    if (hasCurrentFrame_ && renderer_.hasFrame()) add(L"presentedFrameIndex", std::to_wstring(renderer_.frame().meta.frameIndex));
    else add(L"presentedFrameIndex", L"-1");
    const bool animButtons = animated_ && animationLoaded_ && !gridMode_ && !closed_;
    add(L"animationPlayButtonVisible", b(animButtons && playPauseBtn_ && playPauseBtn_.Visibility() == Visibility::Visible));
    add(L"animationPlayButtonName", animButtons ? (animationPlaying_ ? L"暂停动画" : L"播放动画") : L"");
    add(L"animationQuickPlayButtonVisible", b(animButtons && quickPlayPauseBtn_ && quickPlayPauseBtn_.Visibility() == Visibility::Visible));
    add(L"animationQuickPlayButtonName", animButtons ? (animationPlaying_ ? L"暂停动画" : L"播放动画") : L"");
    // ---------- 第三轮「流光」状态（只新增字段，旧字段保留） ----------
    add(L"gridStyle", gridStyleSetting_);
    add(L"motionPreset", motionPreset_);
    add(L"reduceMotion", b(motionProfile_.reduce));
    add(L"glassEnabled", b(glassEnabledSetting_ && palette_.glassEnabled));
    add(L"ambientEnabled", b(ambientEnabledSetting_));
    add(L"canvasBackdrop", canvasBackdropSetting_);
    add(L"viewerHeaderMode", viewerHeaderMode_);
    add(L"autoHideSeconds", std::to_wstring(autoHideSeconds_));
    add(L"filmstripMode", filmstripModeSetting_);
    add(L"filmstripSize", filmstripSizeSetting_);
    add(L"chromeVisible", b(chromeVisible_));
    add(L"chromeLayerVisible", b(chromeLayer_ && chromeLayer_.Visibility() == Visibility::Visible));
    add(L"filmstripOn", b(filmstripOn_));
    add(L"stripShown", b(stripHost_ && stripHost_.Visibility() == Visibility::Visible));
    add(L"zoomMenuOpen", b(zoomMenuOpen_));
    add(L"zoomHudVisible", b(zoomHudPill_ && zoomHudPill_.Visibility() == Visibility::Visible));
    add(L"zoomIslandVisible", b(controlIsland_ && controlIsland_.Visibility() == Visibility::Visible));
    add(L"transitionActive", b(transitionActive_));
    add(L"transitionOpening", b(transitionOpening_));
    add(L"quickBarShown", b(quickBarShown_));
    add(L"quickAsBrowser", b(quickAsBrowser_));
    add(L"viewerCenterTitle", viewerCenterTitle_ ? std::wstring(viewerCenterTitle_.Text().c_str()) : L"");
    add(L"viewerCenterSub", viewerCenterSub_ ? std::wstring(viewerCenterSub_.Text().c_str()) : L"");
    add(L"infoVisibleRowCount", std::to_wstring([this]() { int c = 0; for (const auto& kv : infoExtraRows_) if (kv.second && kv.second.Visibility() == Visibility::Visible) ++c; return c; }()));
    add(L"photoMetaValid", b(photoMeta_.valid));
    add(L"photoMetaDateTaken", photoMeta_.dateTaken);
    add(L"photoMetaCamera", photoMeta_.cameraModel);
    add(L"photoMetaLens", photoMeta_.lensModel);
    add(L"photoMetaExposure", photoMeta_.exposureTime);
    add(L"photoMetaFNumber", photoMeta_.fNumber);
    add(L"photoMetaIso", photoMeta_.iso);
    add(L"photoMetaFocal", photoMeta_.focalLength);
    add(L"photoMetaColorSpace", photoMeta_.colorSpace);
    add(L"photoMetaBitDepth", photoMeta_.bitDepth);
    add(L"chromeHover", b(chromeHover_));
    add(L"chromeFocusHold", b(chromeFocusHold_));
    add(L"dragging", b(dragging_));
    add(L"inspectorX", infoPanel_ ? std::to_wstring(infoPanel_.ActualWidth()) : L"0");
    add(L"filmstripWidth", stripHost_ ? std::to_wstring(stripHost_.ActualWidth()) : L"0");
    add(L"topLeftWidth", topLeftPill_ ? std::to_wstring(topLeftPill_.ActualWidth()) : L"0");
    add(L"chromeOpacity", topLeftPill_ ? std::to_wstring(topLeftPill_.Opacity()) : L"0");
    add(L"quickish", b(quickBar_ && quickBar_.Visibility() == Visibility::Visible));
    add(L"swapPanelVisible", b(swapPanel_ && swapPanel_.Visibility() == Visibility::Visible));
    add(L"gridHostVisible", b(gridHost_ && gridHost_.Visibility() == Visibility::Visible));
    add(L"emptyStateVisible", b(emptyState_ && emptyState_.Visibility() == Visibility::Visible));
    add(L"errorOverlayVisible", b(errorOverlay_ && errorOverlay_.Visibility() == Visibility::Visible));
    add(L"sidebarVisible", b(sidebarHost_ && sidebarHost_.Visibility() == Visibility::Visible));
    add(L"infoPanelVisible", b(infoPanel_ && infoPanel_.Visibility() == Visibility::Visible));
    add(L"chromeLayerHit", b(chromeLayer_ && chromeLayer_.IsHitTestVisible()));
    add(L"quickBarHeight", quickBar_ ? std::to_wstring(quickBar_.ActualHeight()) : L"0");
    add(L"viewportImageW", std::to_wstring(viewport_.imageW()));
    add(L"viewportImageH", std::to_wstring(viewport_.imageH()));
    add(L"zoomSliderRevealed", b(zoomSliderRevealed_));
    add(L"zoomSliderWidth", zoomSlider_ ? std::to_wstring(zoomSlider_.Width()) : L"0");
    add(L"sideNavVisible", b(sideNavVisible_));
    add(L"prevOpacity", prevBtn_ ? std::to_wstring(prevBtn_.Opacity()) : L"0");
    add(L"nextOpacity", nextBtn_ ? std::to_wstring(nextBtn_.Opacity()) : L"0");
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
        if (cmd == L"anim_toggle") { ToggleAnimationPlayback(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"anim_play") { AnimationPlay(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"anim_pause") { AnimationPause(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"anim_seek") {
            const int frame = std::stoi(arg);
            const bool ok = AnimationSeek(frame);
            CompleteAutomationCommand(seq, ok, ok ? L"" : L"seek failed"); return;
        }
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
            ClearHistoryFromUi();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_history") {
            if (!storeReady_) { CompleteAutomationCommand(seq, false, L"no storage"); return; }
            const bool on = arg == L"1";
            if (arg != L"0" && arg != L"1") { CompleteAutomationCommand(seq, false, L"bad history flag"); return; }
            SetHistoryEnabledFromUi(on);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_disk_cache") {
            if (arg != L"0" && arg != L"1") { CompleteAutomationCommand(seq, false, L"bad disk cache flag"); return; }
            if (!thumbDiskCache_ || !thumbDiskCache_->ready()) { CompleteAutomationCommand(seq, false, L"disk cache unavailable"); return; }
            const bool ok = SetDiskCacheEnabledFromUi(arg == L"1");
            CompleteAutomationCommand(seq, ok, ok ? L"" : L"disk cache unavailable"); return;
        }
        if (cmd == L"clear_thumb_cache") {
            const bool ok = ClearThumbnailDiskCache();
            CompleteAutomationCommand(seq, ok, ok ? L"" : L"disk cache unavailable"); return;
        }
        if (cmd == L"scan_thumb_cache") {
            const bool ok = ScanThumbnailDiskCache();
            CompleteAutomationCommand(seq, ok, ok ? L"" : L"disk cache unavailable"); return;
        }
        if (cmd == L"idle_trim_now") {
            PerformIdleTrim();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_idle_ms") {
            if (arg.empty()) { CompleteAutomationCommand(seq, false, L"missing idle ms"); return; }
            const double ms = std::stod(arg);
            if (!std::isfinite(ms) || ms < 0.0) { CompleteAutomationCommand(seq, false, L"bad idle ms"); return; }
            idleDelayMs_ = ms;
            lastInputActivityMs_ = steadyMs(); // 从命令生效时刻重新计时
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"relink_favorite") {
            const auto sep = arg.find(L' ');
            if (sep == std::wstring::npos) { CompleteAutomationCommand(seq, false, L"missing path"); return; }
            const std::wstring sel = arg.substr(0, sep);
            std::wstring newPath = arg.substr(sep + 1);
            int idx = -1;
            const bool numeric = !sel.empty() && sel.find_first_not_of(L"0123456789") == std::wstring::npos;
            if (numeric) {
                idx = std::stoi(sel);
            } else {
                for (std::size_t i = 0; i < favorites_.size(); ++i) {
                    const auto name = favorites_[i].alias.empty() ? fileNameOf(favorites_[i].path) : favorites_[i].alias;
                    const std::wstring prefix = name + L" ";
                    if (arg.rfind(prefix, 0) == 0) { idx = static_cast<int>(i); newPath = arg.substr(prefix.size()); break; }
                }
            }
            if (idx < 0 || idx >= static_cast<int>(favorites_.size())) { CompleteAutomationCommand(seq, false, L"favorite not found"); return; }
            const bool ok = RelinkFavorite(favorites_[static_cast<std::size_t>(idx)], newPath);
            CompleteAutomationCommand(seq, ok, ok ? L"" : L"relink failed"); return;
        }
        if (cmd == L"favorite_open" || cmd == L"rename_favorite") {
            int idx = -1;
            const bool numeric = !arg.empty() && arg.find_first_not_of(L"0123456789") == std::wstring::npos;
            if (numeric) idx = std::stoi(arg);
            else {
                for (std::size_t i = 0; i < favorites_.size(); ++i) {
                    const auto name = favorites_[i].alias.empty() ? fileNameOf(favorites_[i].path) : favorites_[i].alias;
                    if (name == arg) { idx = static_cast<int>(i); break; }
                }
            }
            if (idx < 0 || idx >= static_cast<int>(favorites_.size())) { CompleteAutomationCommand(seq, false, L"favorite not found"); return; }
            if (cmd == L"favorite_open") OpenFolderFromSidebar(favorites_[static_cast<std::size_t>(idx)]);
            else OpenRenameFavorite(favorites_[static_cast<std::size_t>(idx)]);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"favorite_reorder") {
            std::wistringstream iss(arg); int from = -1, to = -1; iss >> from >> to;
            if (from < 0 || from >= static_cast<int>(favorites_.size())) { CompleteAutomationCommand(seq, false, L"bad from index"); return; }
            if (iss.fail()) { CompleteAutomationCommand(seq, false, L"bad target index"); return; }
            ReorderFavoriteTo(favorites_[static_cast<std::size_t>(from)].id, to);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"sidebar_resize") {
            const double dip = std::stod(arg);
            SetSidebarWidthDip(dip, true);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"watcher_overflow") { OnWatcherEvent(true); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"grid_scroll_to") {
            if (!gridMode_) { CompleteAutomationCommand(seq, false, L"not in grid"); return; }
            grid_.setVerticalOffset(std::stod(arg));
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"grid_column_wheel") {
            if (!gridMode_) { CompleteAutomationCommand(seq, false, L"not in grid"); return; }
            grid_.adjustTargetColumnWidthByWheel(std::stod(arg));
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"grid_open") {
            const int idx = std::stoi(arg);
            if (idx < 0 || idx >= static_cast<int>(entries_.size())) { CompleteAutomationCommand(seq, false, L"bad index"); return; }
            OnGridOpen(idx);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_grid_style") {
            int style = 0;
            if (arg == L"aspect") style = 1; else if (arg == L"file") style = 2; else if (arg == L"immersive") style = 0;
            else style = std::clamp(std::stoi(arg), 0, 2);
            SetGridViewStyle(style, true);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_motion") {
            if (arg != L"fluid" && arg != L"balanced" && arg != L"speed") { CompleteAutomationCommand(seq, false, L"bad motion"); return; }
            motionPreset_ = arg;
            SaveFluidString("fluid.motionPreset", motionPreset_);
            ApplyMotionPreferences();
            if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"toggle_filmstrip") { ToggleFilmstrip(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"set_reduce_motion") {
            if (arg != L"0" && arg != L"1") { CompleteAutomationCommand(seq, false, L"bad reduce motion flag"); return; }
            reduceMotionSetting_ = (arg == L"1");
            SaveFluidBool("fluid.reduceMotion", reduceMotionSetting_);
            ApplyMotionPreferences();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"open_settings") { OpenSettings(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"set_chrome") {
            if (arg != L"0" && arg != L"1") { CompleteAutomationCommand(seq, false, L"bad chrome flag"); return; }
            chromeVisible_ = (arg == L"1");
            UpdateChromeState(chromeVisible_, false);
            if (chromeTimer_) chromeTimer_.Stop();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_canvas_backdrop") {
            if (arg != L"auto" && arg != L"cinema" && arg != L"lightbox" && arg != L"ambient") { CompleteAutomationCommand(seq, false, L"bad backdrop"); return; }
            canvasBackdropSetting_ = arg;
            SaveFluidString("fluid.canvasBackdrop", arg);
            ApplyBackdropPreferences();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_glass") {
            glassEnabledSetting_ = (arg == L"1");
            SaveFluidBool("fluid.glassEnabled", glassEnabledSetting_);
            ApplyMotionPreferences();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_ambient") {
            ambientEnabledSetting_ = (arg == L"1");
            SaveFluidBool("fluid.ambientEnabled", ambientEnabledSetting_);
            ApplyBackdropPreferences();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"zoom_menu_open") { OpenZoomMenu(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"zoom_menu_close") { CloseZoomMenu(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"quick_to_gallery") { EnterGalleryFromQuickLook(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"wake_chrome") { WakeChrome(true); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"sort") {
            std::wistringstream iss(arg); std::wstring field, desc; iss >> field >> desc;
            shijing::SortSpec spec{};
            if (field == L"modified") spec.field = shijing::SortField::Modified;
            else if (field == L"size") spec.field = shijing::SortField::Size;
            else if (field == L"name") spec.field = shijing::SortField::Name;
            else { CompleteAutomationCommand(seq, false, L"bad sort field"); return; }
            spec.descending = (desc == L"desc" || desc == L"1");
            SetSort(spec);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"set_high_contrast") {
            if (arg != L"0" && arg != L"1") { CompleteAutomationCommand(seq, false, L"bad flag"); return; }
            highContrastSim_ = (arg == L"1");
            ApplyThemeToUi();
            if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"tab") {
            const bool backward = arg.find(L"shift") != std::wstring::npos;
            if (IsDialogOpen()) MoveFocusInDialog(backward);
            else MoveFocusByTab(backward);
            CompleteAutomationCommand(seq, true, L""); return;
        }
        if (cmd == L"focus_main") { FocusMain(); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"more_open") { ShowMoreMenu(moreBtn_); CompleteAutomationCommand(seq, true, L""); return; }
        if (cmd == L"resize") {
            std::wistringstream iss(arg); int w = 1160, h = 720; iss >> w >> h;
            // 自动化参数是 DIP；AppWindow.Resize 接收物理像素，按 XAML 栅格化缩放换算。
            double dpi = 1.0;
            try { if (root_.XamlRoot()) dpi = root_.XamlRoot().RasterizationScale(); } catch (...) {}
            if (dpi <= 0.0) dpi = 1.0;
            try {
                AppWindow().Resize(winrt::Windows::Graphics::SizeInt32{
                    static_cast<int>(std::lround(w * dpi)), static_cast<int>(std::lround(h * dpi)) });
            } catch (...) {}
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
        if (cmd == L"renderer_device_lost") {
            if (!hasCurrentFrame_ || !renderer_.hasFrame()) { CompleteAutomationCommand(seq, false, L"no frame"); return; }
            if (!rendererAttached_ || !renderer_.attached()) { CompleteAutomationCommand(seq, false, L"renderer not attached"); return; }
            if (!renderer_.simulateDeviceLossForTest()) { CompleteAutomationCommand(seq, false, L"simulate device loss not armed"); return; }
            const std::uint64_t consumedBefore = renderer_.simulatedLossCount();
            RenderCanvasNow();
            if (rendererFailed_) { CompleteAutomationCommand(seq, false, L"renderer recovery failed"); return; }
            if (renderer_.simulatedLossCount() <= consumedBefore) { CompleteAutomationCommand(seq, false, L"loss not consumed by render"); return; }
            CompleteAutomationCommand(seq, true, L"");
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
