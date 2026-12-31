#include "shijing/viewport.h"

#include <algorithm>
#include <cmath>

namespace shijing {

namespace {

// 物理像素下的浮点容差。仅用于判定“恰好等于视口”的边界，不改变正常夹紧公式。
constexpr double kEdgeEps = 1e-9;

bool isPositiveFinite(double value) {
    return std::isfinite(value) && value > 0.0;
}

double sanitizeDimension(double value) {
    return isPositiveFinite(value) ? value : 0.0;
}

} // namespace

double fitScale(double imageW, double imageH, double viewportW, double viewportH) {
    if (!isPositiveFinite(imageW) || !isPositiveFinite(imageH) || !isPositiveFinite(viewportW) ||
        !isPositiveFinite(viewportH)) {
        return 0.0;
    }
    return std::min(viewportW / imageW, viewportH / imageH);
}

// 交接书 7.2 的参考实现：长度小于视口时居中，否则保持指针下的图像点并夹紧到边界。
double zoomAxis(double offset, double pointer, double oldScale, double newScale, double pixels, double viewport) {
    if (!isPositiveFinite(oldScale) || !isPositiveFinite(newScale) || !isPositiveFinite(pixels) ||
        !isPositiveFinite(viewport)) {
        return offset;
    }
    const double length = pixels * newScale;
    if (length <= viewport) {
        return (viewport - length) / 2.0;
    }
    const double t = pointer - (pointer - offset) * newScale / oldScale;
    return std::clamp(t, viewport - length, 0.0);
}

double clampAxis(double offset, double pixels, double scale, double viewport) {
    if (!std::isfinite(offset)) {
        offset = 0.0;
    }
    if (!isPositiveFinite(pixels) || !isPositiveFinite(scale) || !isPositiveFinite(viewport)) {
        return 0.0;
    }
    const double length = pixels * scale;
    // 视口尺寸来自 DPI 换算，可能比按 fit 算出的长度大/小一个舍入单位；此时仍视作恰好铺满。
    if (length <= viewport + kEdgeEps) {
        const double centered = (viewport - length) / 2.0;
        return centered > 0.0 ? centered : 0.0;
    }
    return std::clamp(offset, viewport - length, 0.0);
}

ZoomLimits zoomLimits(double fit) {
    if (!isPositiveFinite(fit)) {
        return ZoomLimits{0.0, 1.0};
    }
    return ZoomLimits{std::min(fit / 4.0, 1.0), std::max(16.0 * fit, 1.0)};
}

bool nearlyEqual(double a, double b, double eps) {
    if (std::isnan(a) || std::isnan(b)) {
        return false;
    }
    if (a == b) {
        return true;
    }
    return std::abs(a - b) <= eps;
}

void Viewport::setImage(double imageW, double imageH) {
    imageW_ = sanitizeDimension(imageW);
    imageH_ = sanitizeDimension(imageH);
    // 换图默认回到适应模式。
    fitMode_ = true;
    applyFitInternal();
    clampInternal();
}

void Viewport::setViewport(double viewportW, double viewportH) {
    onViewportChanged(viewportW, viewportH);
}

void Viewport::reset() {
    *this = Viewport{};
}

void Viewport::fit() {
    fitMode_ = true;
    applyFitInternal();
    clampInternal();
}

void Viewport::zoomTo(double newScale, double pointerX, double pointerY) {
    if (!hasImage() || !hasViewport() || !isPositiveFinite(scale_) || !std::isfinite(newScale) ||
        !std::isfinite(pointerX) || !std::isfinite(pointerY)) {
        return;
    }
    const ZoomLimits limits = zoomLimits(shijing::fitScale(imageW_, imageH_, viewportW_, viewportH_));
    const double target = std::clamp(newScale, limits.minScale, limits.maxScale);
    const double oldScale = scale_;
    offsetX_ = zoomAxis(offsetX_, pointerX, oldScale, target, imageW_, viewportW_);
    offsetY_ = zoomAxis(offsetY_, pointerY, oldScale, target, imageH_, viewportH_);
    scale_ = target;
    fitMode_ = false;
    clampInternal();
}

void Viewport::zoomBy(double factor, double pointerX, double pointerY) {
    if (!hasImage() || !hasViewport() || !isPositiveFinite(scale_) || !std::isfinite(factor) || factor <= 0.0) {
        return;
    }
    zoomTo(scale_ * factor, pointerX, pointerY);
}

void Viewport::panBy(double dx, double dy) {
    if (!hasImage() || !hasViewport() || !std::isfinite(dx) || !std::isfinite(dy)) {
        return;
    }
    offsetX_ += dx;
    offsetY_ += dy;
    clampInternal();
}

void Viewport::setOffset(double x, double y) {
    if (!hasImage() || !hasViewport() || !std::isfinite(x) || !std::isfinite(y)) {
        return;
    }
    offsetX_ = x;
    offsetY_ = y;
    clampInternal();
}

void Viewport::snapAt100() {
    if (!hasImage() || !hasViewport() || !isPositiveFinite(scale_)) {
        return;
    }
    // 只在接近实际大小时吸附，避免影响普通缩放。
    // 0.004 与 App 调用 snapAt100 的门限一致，保证调用方判定“接近 100%”后这里一定吸附。
    if (!nearlyEqual(scale_, 1.0, 0.004)) {
        return;
    }
    scale_ = 1.0;
    const auto snapAxis = [](double offset, double pixels, double viewport) {
        const double rounded = std::round(offset);
        if (pixels > viewport + kEdgeEps) {
            return std::clamp(rounded, viewport - pixels, 0.0);
        }
        if (pixels < viewport - kEdgeEps) {
            // 小图居中时若视口与图宽奇偶不同，精确居中会落在半像素上；
            // 100% 时优先保证原点为整数物理像素，允许亚像素级偏离几何中心。
            return std::clamp(rounded, 0.0, viewport - pixels);
        }
        return 0.0;
    };
    offsetX_ = snapAxis(offsetX_, imageW_, viewportW_);
    offsetY_ = snapAxis(offsetY_, imageH_, viewportH_);
}

void Viewport::onViewportChanged(double viewportW, double viewportH) {
    const double newW = sanitizeDimension(viewportW);
    const double newH = sanitizeDimension(viewportH);
    if (fitMode_) {
        viewportW_ = newW;
        viewportH_ = newH;
        // 视口为 0（最小化）时 applyFitInternal 保留旧变换，恢复后再重新适应。
        applyFitInternal();
        clampInternal();
        return;
    }
    if (!hasImage() || !isPositiveFinite(scale_)) {
        viewportW_ = newW;
        viewportH_ = newH;
        offsetX_ = 0.0;
        offsetY_ = 0.0;
        return;
    }

    // 自由缩放：保持旧视口中心对应的图像点。
    // 旧视口无效（最小化）时，偏移按“中心在 (0,0)”的约定保存，恢复时据此还原中心。
    double sourceCenterX = 0.0;
    double sourceCenterY = 0.0;
    if (hasViewport()) {
        sourceCenterX = (viewportW_ * 0.5 - offsetX_) / scale_;
        sourceCenterY = (viewportH_ * 0.5 - offsetY_) / scale_;
    } else {
        sourceCenterX = -offsetX_ / scale_;
        sourceCenterY = -offsetY_ / scale_;
    }

    viewportW_ = newW;
    viewportH_ = newH;
    if (hasViewport()) {
        offsetX_ = viewportW_ * 0.5 - sourceCenterX * scale_;
        offsetY_ = viewportH_ * 0.5 - sourceCenterY * scale_;
    } else {
        offsetX_ = -sourceCenterX * scale_;
        offsetY_ = -sourceCenterY * scale_;
    }
    clampInternal();
}

void Viewport::applyFitInternal() {
    if (!hasImage()) {
        scale_ = 1.0;
        offsetX_ = 0.0;
        offsetY_ = 0.0;
        return;
    }
    if (!hasViewport()) {
        return;
    }
    const double f = shijing::fitScale(imageW_, imageH_, viewportW_, viewportH_);
    if (!isPositiveFinite(f)) {
        return;
    }
    scale_ = f;
    offsetX_ = (viewportW_ - imageW_ * scale_) / 2.0;
    offsetY_ = (viewportH_ - imageH_ * scale_) / 2.0;
}

void Viewport::clampInternal() {
    if (!hasImage()) {
        offsetX_ = 0.0;
        offsetY_ = 0.0;
        return;
    }
    if (!hasViewport()) {
        return;
    }
    offsetX_ = clampAxis(offsetX_, imageW_, scale_, viewportW_);
    offsetY_ = clampAxis(offsetY_, imageH_, scale_, viewportH_);
}

bool Viewport::overflowsHorizontally() const {
    return hasImage() && hasViewport() && isPositiveFinite(scale_) &&
           imageW_ * scale_ > viewportW_ + kEdgeEps;
}

bool Viewport::overflowsVertically() const {
    return hasImage() && hasViewport() && isPositiveFinite(scale_) &&
           imageH_ * scale_ > viewportH_ + kEdgeEps;
}

bool Viewport::canPan() const {
    return overflowsHorizontally() || overflowsVertically();
}

bool Viewport::at100() const {
    return hasImage() && hasViewport() && nearlyEqual(scale_, 1.0);
}

Point Viewport::canvasFromSource(double sx, double sy) const {
    return Point{offsetX_ + sx * scale_, offsetY_ + sy * scale_};
}

Point Viewport::sourceFromCanvas(double cx, double cy) const {
    if (!isPositiveFinite(scale_)) {
        return Point{0.0, 0.0};
    }
    return Point{(cx - offsetX_) / scale_, (cy - offsetY_) / scale_};
}

Rect Viewport::visibleSourceRect() const {
    if (!hasImage() || !hasViewport() || !isPositiveFinite(scale_)) {
        return Rect{};
    }
    const double left = std::max(0.0, (0.0 - offsetX_) / scale_);
    const double top = std::max(0.0, (0.0 - offsetY_) / scale_);
    const double right = std::min(imageW_, (viewportW_ - offsetX_) / scale_);
    const double bottom = std::min(imageH_, (viewportH_ - offsetY_) / scale_);
    if (right <= left || bottom <= top) {
        return Rect{};
    }
    return Rect{left, top, right - left, bottom - top};
}

} // namespace shijing
