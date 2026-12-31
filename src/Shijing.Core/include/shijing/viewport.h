#pragma once

#include "shijing/types.h"

namespace shijing {

// 所有坐标和倍率均以物理像素计算，不使用 DIP。
struct ZoomLimits {
    double minScale = 0.0;
    double maxScale = 0.0;
};

double fitScale(double imageW, double imageH, double viewportW, double viewportH);
double zoomAxis(double offset, double pointer, double oldScale, double newScale, double pixels, double viewport);
double clampAxis(double offset, double pixels, double scale, double viewport);
ZoomLimits zoomLimits(double fit);
bool nearlyEqual(double a, double b, double eps = 1e-9);

// 视图变换：图像源点 (0,0) 映射到画布物理坐标 (x,y)，图像像素按 scale 缩放。
// fitMode 为 true 时缩放始终跟随视口自适应并居中；自由缩放时保持中心图像点。
class Viewport {
public:
    Viewport() = default;

    void setImage(double imageW, double imageH);
    void setViewport(double viewportW, double viewportH);
    void reset();
    void fit();
    void zoomTo(double newScale, double pointerX, double pointerY);
    void zoomBy(double factor, double pointerX, double pointerY);
    void panBy(double dx, double dy);
    void setOffset(double x, double y);
    void snapAt100();
    void onViewportChanged(double viewportW, double viewportH);

    double imageW() const { return imageW_; }
    double imageH() const { return imageH_; }
    double viewportW() const { return viewportW_; }
    double viewportH() const { return viewportH_; }
    double scale() const { return scale_; }
    double x() const { return offsetX_; }
    double y() const { return offsetY_; }
    double fit() const { return shijing::fitScale(imageW_, imageH_, viewportW_, viewportH_); }
    double fitFactor() const { return shijing::fitScale(imageW_, imageH_, viewportW_, viewportH_); }
    bool fitMode() const { return fitMode_; }
    bool hasImage() const { return imageW_ > 0.0 && imageH_ > 0.0; }
    bool hasViewport() const { return viewportW_ > 0.0 && viewportH_ > 0.0; }
    bool overflowsHorizontally() const;
    bool overflowsVertically() const;
    bool canPan() const;
    bool at100() const;
    Point canvasFromSource(double sx, double sy) const;
    Point sourceFromCanvas(double cx, double cy) const;
    Rect visibleSourceRect() const;

private:
    void applyFitInternal();
    void clampInternal();

    double imageW_ = 0.0;
    double imageH_ = 0.0;
    double viewportW_ = 0.0;
    double viewportH_ = 0.0;
    double scale_ = 1.0;
    double offsetX_ = 0.0;
    double offsetY_ = 0.0;
    bool fitMode_ = true;
};

} // namespace shijing
