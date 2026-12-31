#include "shijing/viewport.h"

#include "test_harness.h"

#include <cmath>

namespace {

using shijing::Point;
using shijing::Rect;
using shijing::Viewport;
using shijing::ZoomLimits;

bool allFinite(const Viewport& v) {
    return std::isfinite(v.scale()) && std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.fit()) &&
           std::isfinite(v.imageW()) && std::isfinite(v.imageH()) && std::isfinite(v.viewportW()) &&
           std::isfinite(v.viewportH());
}

// 平移/缩放后不得露出额外空白：溢出轴必须始终铺满视口，未溢出轴必须完整落在视口内。
void checkNoBlank(testing::Context& ctx, const Viewport& v) {
    const double shownW = v.imageW() * v.scale();
    const double shownH = v.imageH() * v.scale();
    const double left = v.x();
    const double top = v.y();
    const double right = left + shownW;
    const double bottom = top + shownH;
    const double eps = 1e-9;
    bool horizontal = false;
    if (shownW > v.viewportW() + eps) {
        horizontal = left <= eps && right >= v.viewportW() - eps;
    } else {
        horizontal = left >= -eps && right <= v.viewportW() + eps;
    }
    bool vertical = false;
    if (shownH > v.viewportH() + eps) {
        vertical = top <= eps && bottom >= v.viewportH() - eps;
    } else {
        vertical = top >= -eps && bottom <= v.viewportH() + eps;
    }
    CHECK(ctx, horizontal);
    CHECK(ctx, vertical);
}

// Viewport 同时有 void fit()（执行适应）与 double fit() const（读取适应倍率）；
// 非 const 对象上直接 v.fit() 会选中 mutator，这里通过 const 引用读取倍率。
double fitOf(const Viewport& v) {
    return v.fit(); // 经 const 引用选中 double fit() const 读取适应倍率
}

void setupT05(Viewport& v) {
    v.setViewport(1800.0, 1200.0);
    v.setImage(4000.0, 3000.0);
}

void testZoomAxisReference(testing::Context& ctx) {
    // 交接书 7.2 的参考断言。
    CHECK_NEAR(ctx, shijing::zoomAxis(100.0, 900.0, 0.4, 1.0, 4000.0, 1800.0), -1100.0, 1e-8);
    CHECK_NEAR(ctx, shijing::zoomAxis(0.0, 600.0, 0.4, 1.0, 3000.0, 1200.0), -900.0, 1e-8);
    CHECK_NEAR(ctx, shijing::zoomAxis(0.0, 80.0, 1.0, 0.5, 100.0, 300.0), 125.0, 1e-8);
    CHECK_NEAR(ctx, shijing::zoomAxis(-300.0, 0.0, 1.0, 0.5, 500.0, 200.0), -50.0, 1e-8);
    CHECK_NEAR(ctx, shijing::zoomAxis(0.0, 160.0, 1.0, 0.5, 500.0, 200.0), 0.0, 1e-8);

    // 非法输入安全退化，不产生 NaN。
    CHECK_NEAR(ctx, shijing::zoomAxis(12.0, 0.0, 0.0, 1.0, 100.0, 100.0), 12.0, 0.0);
    CHECK_NEAR(ctx, shijing::zoomAxis(12.0, 0.0, 1.0, 1.0, 100.0, 0.0), 12.0, 0.0);
}

void testFitLimitsAndClamp(testing::Context& ctx) {
    CHECK_NEAR(ctx, shijing::fitScale(4000.0, 3000.0, 1800.0, 1200.0), 0.4, 1e-12);
    CHECK_NEAR(ctx, shijing::fitScale(100.0, 50.0, 200.0, 200.0), 2.0, 1e-12); // 小图默认放大适应
    CHECK_NEAR(ctx, shijing::fitScale(4000.0, 3000.0, 0.0, 1200.0), 0.0, 0.0);
    CHECK_NEAR(ctx, shijing::fitScale(4000.0, 3000.0, 1800.0, 0.0), 0.0, 0.0);
    CHECK_NEAR(ctx, shijing::fitScale(0.0, 3000.0, 1800.0, 1200.0), 0.0, 0.0);
    CHECK_NEAR(ctx, shijing::fitScale(4000.0, 0.0, 1800.0, 1200.0), 0.0, 0.0);
    CHECK_NEAR(ctx, shijing::fitScale(-1.0, 3000.0, 1800.0, 1200.0), 0.0, 0.0);

    const ZoomLimits small = shijing::zoomLimits(0.4);
    CHECK_NEAR(ctx, small.minScale, 0.1, 1e-12);
    CHECK_NEAR(ctx, small.maxScale, 6.4, 1e-12);
    const ZoomLimits large = shijing::zoomLimits(10.0);
    CHECK_NEAR(ctx, large.minScale, 1.0, 1e-12);
    CHECK_NEAR(ctx, large.maxScale, 160.0, 1e-12);
    const ZoomLimits tiny = shijing::zoomLimits(0.01);
    CHECK_NEAR(ctx, tiny.minScale, 0.0025, 1e-12);
    CHECK_NEAR(ctx, tiny.maxScale, 1.0, 1e-12);

    // 100% 永远在滚轮倍率范围内。
    const double fits[] = {0.001, 0.01, 0.06, 0.2, 0.4, 0.99, 1.0, 3.0, 10.0, 100.0};
    for (double f : fits) {
        const ZoomLimits limits = shijing::zoomLimits(f);
        CHECK(ctx, limits.minScale <= 1.0 + 1e-12);
        CHECK(ctx, limits.maxScale >= 1.0 - 1e-12);
        CHECK(ctx, limits.minScale <= limits.maxScale);
    }

    CHECK_NEAR(ctx, shijing::clampAxis(0.0, 2000.0, 1.0, 1000.0), 0.0, 1e-12);
    CHECK_NEAR(ctx, shijing::clampAxis(100.0, 2000.0, 1.0, 1000.0), 0.0, 1e-12);
    CHECK_NEAR(ctx, shijing::clampAxis(-500.0, 2000.0, 1.0, 1000.0), -500.0, 1e-12);
    CHECK_NEAR(ctx, shijing::clampAxis(-2000.0, 2000.0, 1.0, 1000.0), -1000.0, 1e-12);
    CHECK_NEAR(ctx, shijing::clampAxis(-500.0, 500.0, 1.0, 1000.0), 250.0, 1e-12);
    CHECK_NEAR(ctx, shijing::clampAxis(0.0, 1200.0, 0.5, 600.0), 0.0, 1e-12);
    CHECK_NEAR(ctx, shijing::clampAxis(10.0, 0.0, 1.0, 1000.0), 0.0, 1e-12);

    CHECK(ctx, shijing::nearlyEqual(0.1 + 0.2, 0.3, 1e-9));
    CHECK(ctx, !shijing::nearlyEqual(1.0, 2.0, 1e-9));
    CHECK(ctx, shijing::nearlyEqual(5.0, 5.0, 1e-9));
    const double nan = std::nan("");
    CHECK(ctx, !shijing::nearlyEqual(nan, nan, 1e-9));
}

void testT05Reference(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    CHECK(ctx, v.fitMode());
    CHECK(ctx, v.hasImage());
    CHECK(ctx, v.hasViewport());
    CHECK_NEAR(ctx, fitOf(v), 0.4, 1e-12);
    CHECK_NEAR(ctx, v.scale(), 0.4, 1e-12);
    CHECK_NEAR(ctx, v.x(), 100.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    CHECK(ctx, !v.at100());
    CHECK(ctx, !v.overflowsHorizontally());
    CHECK(ctx, !v.overflowsVertically());
    CHECK(ctx, !v.canPan());
    checkNoBlank(ctx, v);

    // 适应时整图可见，中心对应图像 (2000,1500)。
    Point topLeft = v.canvasFromSource(0.0, 0.0);
    CHECK_NEAR(ctx, topLeft.x, 100.0, 1e-9);
    CHECK_NEAR(ctx, topLeft.y, 0.0, 1e-9);
    Point center = v.canvasFromSource(2000.0, 1500.0);
    CHECK_NEAR(ctx, center.x, 900.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 600.0, 1e-9);
    Point sourceCenter = v.sourceFromCanvas(900.0, 600.0);
    CHECK_NEAR(ctx, sourceCenter.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, sourceCenter.y, 1500.0, 1e-9);
    Rect full = v.visibleSourceRect();
    CHECK_NEAR(ctx, full.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, full.y, 0.0, 1e-9);
    CHECK_NEAR(ctx, full.w, 4000.0, 1e-9);
    CHECK_NEAR(ctx, full.h, 3000.0, 1e-9);

    // 中心双击到 100%：左上角 (-1100,-900)。
    v.zoomTo(1.0, 900.0, 600.0);
    CHECK(ctx, !v.fitMode());
    CHECK(ctx, v.at100());
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), -1100.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -900.0, 1e-9);
    CHECK(ctx, v.overflowsHorizontally());
    CHECK(ctx, v.overflowsVertically());
    CHECK(ctx, v.canPan());
    checkNoBlank(ctx, v);

    topLeft = v.canvasFromSource(0.0, 0.0);
    CHECK_NEAR(ctx, topLeft.x, -1100.0, 1e-9);
    CHECK_NEAR(ctx, topLeft.y, -900.0, 1e-9);
    center = v.canvasFromSource(2000.0, 1500.0);
    CHECK_NEAR(ctx, center.x, 900.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 600.0, 1e-9);
    sourceCenter = v.sourceFromCanvas(900.0, 600.0);
    CHECK_NEAR(ctx, sourceCenter.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, sourceCenter.y, 1500.0, 1e-9);

    Rect visible = v.visibleSourceRect();
    CHECK_NEAR(ctx, visible.x, 1100.0, 1e-9);
    CHECK_NEAR(ctx, visible.y, 900.0, 1e-9);
    CHECK_NEAR(ctx, visible.w, 1800.0, 1e-9);
    CHECK_NEAR(ctx, visible.h, 1200.0, 1e-9);
}

struct AnchorCase {
    double x;
    double y;
};

void testNonCenterAnchors(testing::Context& ctx) {
    // 未触边时，缩放前后指针下的图像点误差 <= 1e-6 物理像素。
    const AnchorCase anchors[] = {
        {500.0, 400.0}, {1234.5, 777.25}, {250.5, 950.75}, {1799.0, 1.0}, {0.0, 0.0},
    };
    for (const AnchorCase& anchor : anchors) {
        Viewport v;
        setupT05(v);
        v.zoomTo(1.0, 900.0, 600.0);
        const Point before = v.sourceFromCanvas(anchor.x, anchor.y);
        v.zoomTo(1.3, anchor.x, anchor.y);
        const Point after = v.canvasFromSource(before.x, before.y);
        CHECK_NEAR(ctx, after.x, anchor.x, 1e-6);
        CHECK_NEAR(ctx, after.y, anchor.y, 1e-6);
        CHECK_NEAR(ctx, v.scale(), 1.3, 1e-12);
        checkNoBlank(ctx, v);
    }

    // 从适应倍率直接滚轮放大 1.3 倍，同样保持指针下的图像点。
    Viewport wheel;
    setupT05(wheel);
    const Point before = wheel.sourceFromCanvas(500.0, 400.0);
    wheel.zoomBy(1.3, 500.0, 400.0);
    CHECK_NEAR(ctx, wheel.scale(), 0.52, 1e-12);
    const Point after = wheel.canvasFromSource(before.x, before.y);
    CHECK_NEAR(ctx, after.x, 500.0, 1e-6);
    CHECK_NEAR(ctx, after.y, 400.0, 1e-6);
    checkNoBlank(ctx, wheel);

    // 连续缩放仍保持同一锚点。
    const Point beforeAgain = wheel.sourceFromCanvas(500.0, 400.0);
    wheel.zoomBy(1.3, 500.0, 400.0);
    const Point afterAgain = wheel.canvasFromSource(beforeAgain.x, beforeAgain.y);
    CHECK_NEAR(ctx, afterAgain.x, 500.0, 1e-6);
    CHECK_NEAR(ctx, afterAgain.y, 400.0, 1e-6);
    CHECK_NEAR(ctx, wheel.scale(), 0.676, 1e-12);
    checkNoBlank(ctx, wheel);
}

void testEdgeClamping(testing::Context& ctx) {
    // 放大时若锚点会把图像边缘拉进视口，则夹紧到边界。
    Viewport nearTopLeft;
    setupT05(nearTopLeft);
    nearTopLeft.zoomTo(2.0, 10.0, 10.0);
    CHECK_NEAR(ctx, nearTopLeft.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, nearTopLeft.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, nearTopLeft.y(), -40.0, 1e-9);
    checkNoBlank(ctx, nearTopLeft);

    Viewport farBottomRight;
    setupT05(farBottomRight);
    farBottomRight.zoomTo(2.0, 5000.0, 5000.0);
    CHECK_NEAR(ctx, farBottomRight.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, farBottomRight.x(), -6200.0, 1e-9);
    CHECK_NEAR(ctx, farBottomRight.y(), -4800.0, 1e-9);
    checkNoBlank(ctx, farBottomRight);

    // 在右/下边缘锚定放大：图像右/下边贴住视口。
    Viewport bottomRight;
    setupT05(bottomRight);
    bottomRight.zoomTo(2.0, 1800.0, 1200.0);
    CHECK_NEAR(ctx, bottomRight.x(), -6200.0, 1e-9);
    CHECK_NEAR(ctx, bottomRight.y(), -4800.0, 1e-9);
    checkNoBlank(ctx, bottomRight);
}

struct PanCase {
    double dx;
    double dy;
    double expectedX;
    double expectedY;
};

void testPanNoBlank(testing::Context& ctx) {
    // 100% 时向八个方向大幅平移，均不得露出额外空白，并停到精确边界。
    const PanCase cases[] = {
        {-100000.0, 0.0, -2200.0, -900.0},
        {100000.0, 0.0, 0.0, -900.0},
        {0.0, -100000.0, -1100.0, -1800.0},
        {0.0, 100000.0, -1100.0, 0.0},
        {-100000.0, -100000.0, -2200.0, -1800.0},
        {100000.0, 100000.0, 0.0, 0.0},
        {-100000.0, 100000.0, -2200.0, 0.0},
        {100000.0, -100000.0, 0.0, -1800.0},
    };
    for (const PanCase& c : cases) {
        Viewport v;
        setupT05(v);
        v.zoomTo(1.0, 900.0, 600.0);
        v.panBy(c.dx, c.dy);
        CHECK_NEAR(ctx, v.x(), c.expectedX, 1e-9);
        CHECK_NEAR(ctx, v.y(), c.expectedY, 1e-9);
        CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
        checkNoBlank(ctx, v);
    }

    Viewport v;
    setupT05(v);
    v.zoomTo(1.0, 900.0, 600.0);
    v.panBy(-99999.0, -99999.0);
    CHECK_NEAR(ctx, v.x(), -2200.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -1800.0, 1e-9);
    checkNoBlank(ctx, v);
    v.panBy(99999.0, 99999.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    checkNoBlank(ctx, v);
    v.setOffset(-1100.0, -900.0);
    v.panBy(37.0, -51.0);
    CHECK_NEAR(ctx, v.x(), -1063.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -951.0, 1e-9);
    checkNoBlank(ctx, v);

    // setOffset 同样夹紧，不露出额外空白。
    v.setOffset(-99999.0, 99999.0);
    CHECK_NEAR(ctx, v.x(), -2200.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    checkNoBlank(ctx, v);
    v.setOffset(500.0, 500.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    v.setOffset(-1.0, -1.0);
    CHECK_NEAR(ctx, v.x(), -1.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -1.0, 1e-9);
    checkNoBlank(ctx, v);

    // 适应模式下平移/设偏移只会被夹紧回居中。
    Viewport fitView;
    setupT05(fitView);
    fitView.panBy(500.0, -500.0);
    CHECK_NEAR(ctx, fitView.x(), 100.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, fitView.fitMode());
    fitView.setOffset(-500.0, -500.0);
    CHECK_NEAR(ctx, fitView.x(), 100.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, fitView.fitMode());
    checkNoBlank(ctx, fitView);

    // 非 100% 的自由缩放同样有正确边界。
    Viewport freeZoom;
    setupT05(freeZoom);
    freeZoom.zoomTo(0.8, 900.0, 600.0);
    freeZoom.panBy(-100000.0, -100000.0);
    CHECK_NEAR(ctx, freeZoom.x(), -1400.0, 1e-9);
    CHECK_NEAR(ctx, freeZoom.y(), -1200.0, 1e-9);
    checkNoBlank(ctx, freeZoom);
    freeZoom.panBy(100000.0, 100000.0);
    CHECK_NEAR(ctx, freeZoom.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, freeZoom.y(), 0.0, 1e-9);
    checkNoBlank(ctx, freeZoom);
}

void testSmallImageEnlargeFit(testing::Context& ctx) {
    // 小图默认放大适应：200x100 放入 1000x800，fit=5，显示 1000x500，上下居中。
    Viewport v;
    v.setViewport(1000.0, 800.0);
    v.setImage(200.0, 100.0);
    CHECK(ctx, v.fitMode());
    CHECK_NEAR(ctx, fitOf(v), 5.0, 1e-12);
    CHECK_NEAR(ctx, v.scale(), 5.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 150.0, 1e-9);
    CHECK(ctx, !v.overflowsHorizontally());
    CHECK(ctx, !v.overflowsVertically());
    CHECK(ctx, !v.canPan());
    CHECK(ctx, !v.at100());
    checkNoBlank(ctx, v);
    Rect fitRect = v.visibleSourceRect();
    CHECK_NEAR(ctx, fitRect.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, fitRect.y, 0.0, 1e-9);
    CHECK_NEAR(ctx, fitRect.w, 200.0, 1e-9);
    CHECK_NEAR(ctx, fitRect.h, 100.0, 1e-9);

    // 从放大适应缩回 100%：下限为 1，图像 200x100 居中 (400,350)。
    v.zoomTo(1.0, 500.0, 400.0);
    CHECK(ctx, v.at100());
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 400.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 350.0, 1e-9);
    CHECK(ctx, !v.fitMode());
    checkNoBlank(ctx, v);
    Rect hundredRect = v.visibleSourceRect();
    CHECK_NEAR(ctx, hundredRect.w, 200.0, 1e-9);
    CHECK_NEAR(ctx, hundredRect.h, 100.0, 1e-9);

    // 下限 min(fit/4,1)=1：继续缩小被夹紧到 100%。
    v.zoomTo(0.5, 500.0, 400.0);
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 400.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 350.0, 1e-9);
    CHECK(ctx, v.at100());

    // fit=8 的小图：100x100 放入 1000x800，显示 800x800，左右居中 x=100。
    Viewport square;
    square.setViewport(1000.0, 800.0);
    square.setImage(100.0, 100.0);
    CHECK_NEAR(ctx, fitOf(square), 8.0, 1e-12);
    CHECK_NEAR(ctx, square.x(), 100.0, 1e-9);
    CHECK_NEAR(ctx, square.y(), 0.0, 1e-9);
    square.zoomTo(10.0, 500.0, 400.0);
    CHECK_NEAR(ctx, square.scale(), 10.0, 1e-12);
    CHECK_NEAR(ctx, square.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, square.y(), -100.0, 1e-9);
    checkNoBlank(ctx, square);
    square.zoomTo(1.0, 500.0, 400.0);
    CHECK(ctx, square.at100());
    CHECK_NEAR(ctx, square.x(), 450.0, 1e-9);
    CHECK_NEAR(ctx, square.y(), 350.0, 1e-9);
    checkNoBlank(ctx, square);

    // 图像尺寸恰等于视口：fit=1，at100 为真且不可平移。
    Viewport exact;
    exact.setViewport(1800.0, 1200.0);
    exact.setImage(1800.0, 1200.0);
    CHECK_NEAR(ctx, fitOf(exact), 1.0, 1e-12);
    CHECK_NEAR(ctx, exact.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, exact.y(), 0.0, 1e-9);
    CHECK(ctx, exact.fitMode());
    CHECK(ctx, exact.at100());
    CHECK(ctx, !exact.canPan());
    exact.zoomTo(2.0, 900.0, 600.0);
    CHECK_NEAR(ctx, exact.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, exact.x(), -900.0, 1e-9);
    CHECK_NEAR(ctx, exact.y(), -600.0, 1e-9);
    CHECK(ctx, !exact.at100());
    checkNoBlank(ctx, exact);
    exact.zoomTo(1.0, 900.0, 600.0);
    CHECK(ctx, exact.at100());
    CHECK_NEAR(ctx, exact.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, exact.y(), 0.0, 1e-9);
    checkNoBlank(ctx, exact);
}

void testHugeImage(testing::Context& ctx) {
    Viewport v;
    v.setViewport(1800.0, 1200.0);
    v.setImage(20000.0, 20000.0);
    CHECK_NEAR(ctx, fitOf(v), 0.06, 1e-12);
    CHECK_NEAR(ctx, v.scale(), 0.06, 1e-12);
    CHECK_NEAR(ctx, v.x(), 300.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    CHECK(ctx, v.fitMode());
    CHECK(ctx, !v.overflowsHorizontally());
    CHECK(ctx, !v.overflowsVertically());
    CHECK(ctx, !v.at100());
    checkNoBlank(ctx, v);

    // fit=0.06 时上限 max(0.96,1)=1：100% 可达，超大图在 100% 仍可平移。
    const ZoomLimits limits = shijing::zoomLimits(fitOf(v));
    CHECK_NEAR(ctx, limits.minScale, 0.015, 1e-12);
    CHECK_NEAR(ctx, limits.maxScale, 1.0, 1e-12);

    v.zoomTo(0.001, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 0.015, 1e-12);
    CHECK_NEAR(ctx, v.x(), 750.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 450.0, 1e-9);
    checkNoBlank(ctx, v);

    v.zoomTo(1000.0, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK(ctx, v.at100());
    CHECK_NEAR(ctx, v.x(), -9100.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -9400.0, 1e-9);
    CHECK(ctx, v.overflowsHorizontally());
    CHECK(ctx, v.overflowsVertically());
    checkNoBlank(ctx, v);

    // 100% 时向四角平移，边界为 [1800-20000,0] 与 [1200-20000,0]。
    v.panBy(-100000.0, -100000.0);
    CHECK_NEAR(ctx, v.x(), -18200.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -18800.0, 1e-9);
    checkNoBlank(ctx, v);
    v.panBy(100000.0, 100000.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    checkNoBlank(ctx, v);

    // 100% 后视口可见区域。
    v.zoomTo(1.0, 900.0, 600.0);
    Rect visible = v.visibleSourceRect();
    CHECK_NEAR(ctx, visible.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, visible.y, 0.0, 1e-9);
    CHECK_NEAR(ctx, visible.w, 1800.0, 1e-9);
    CHECK_NEAR(ctx, visible.h, 1200.0, 1e-9);
}

void testZeroSizesAndMinimize(testing::Context& ctx) {
    Viewport v;
    CHECK(ctx, !v.hasImage());
    CHECK(ctx, !v.hasViewport());
    CHECK_NEAR(ctx, fitOf(v), 0.0, 0.0);
    CHECK_NEAR(ctx, v.scale(), 1.0, 0.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.y(), 0.0, 0.0);
    CHECK(ctx, v.fitMode());
    CHECK(ctx, !v.at100());
    CHECK(ctx, !v.canPan());
    CHECK(ctx, !v.overflowsHorizontally());
    CHECK(ctx, !v.overflowsVertically());

    // 零图/零视口下调用所有变换入口都不崩溃、不产生 NaN。
    v.fit();
    v.zoomTo(2.0, 0.0, 0.0);
    v.zoomBy(1.3, 10.0, 10.0);
    v.panBy(10.0, 10.0);
    v.setOffset(5.0, 5.0);
    v.snapAt100();
    v.onViewportChanged(0.0, 0.0);
    CHECK(ctx, allFinite(v));
    CHECK(ctx, !v.hasImage());
    CHECK(ctx, !v.hasViewport());
    CHECK_NEAR(ctx, v.x(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.y(), 0.0, 0.0);
    const Rect emptyRect = v.visibleSourceRect();
    CHECK_NEAR(ctx, emptyRect.w, 0.0, 0.0);
    CHECK_NEAR(ctx, emptyRect.h, 0.0, 0.0);

    // 只有视口、没有图。
    v.setViewport(800.0, 600.0);
    CHECK(ctx, v.hasViewport());
    CHECK(ctx, !v.hasImage());
    CHECK_NEAR(ctx, fitOf(v), 0.0, 0.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.y(), 0.0, 0.0);
    CHECK(ctx, !v.at100());
    v.zoomTo(2.0, 400.0, 300.0);
    v.panBy(10.0, 10.0);
    v.snapAt100();
    CHECK(ctx, allFinite(v));
    CHECK(ctx, !v.hasImage());

    // 有图后自动适应：400x300 放入 800x600，fit=2。
    v.setImage(400.0, 300.0);
    CHECK(ctx, v.hasImage());
    CHECK(ctx, v.fitMode());
    CHECK_NEAR(ctx, fitOf(v), 2.0, 1e-12);
    CHECK_NEAR(ctx, v.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    CHECK(ctx, !v.at100());
    CHECK(ctx, !v.canPan());

    // 自由缩放后视口最小化为 0，再恢复：不崩溃且重新适应（fit 模式）。
    v.zoomTo(2.5, 400.0, 300.0);
    CHECK(ctx, !v.fitMode());
    v.setViewport(0.0, 0.0);
    CHECK_NEAR(ctx, v.viewportW(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.viewportH(), 0.0, 0.0);
    CHECK(ctx, allFinite(v));
    v.panBy(100.0, 100.0);
    v.zoomTo(3.0, 0.0, 0.0);
    v.setOffset(10.0, 10.0);
    v.snapAt100();
    v.fit();
    v.setViewport(800.0, 600.0);
    CHECK(ctx, v.fitMode());
    CHECK_NEAR(ctx, v.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);

    // 负尺寸按 0 处理；零图回到无图状态。
    v.setViewport(-100.0, -50.0);
    CHECK_NEAR(ctx, v.viewportW(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.viewportH(), 0.0, 0.0);
    v.setViewport(800.0, 600.0);
    v.setImage(-5.0, -5.0);
    CHECK(ctx, !v.hasImage());
    CHECK_NEAR(ctx, v.scale(), 1.0, 0.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.y(), 0.0, 0.0);
    CHECK_NEAR(ctx, fitOf(v), 0.0, 0.0);
    CHECK(ctx, !v.at100());
    v.setImage(400.0, 300.0);
    CHECK(ctx, v.hasImage());
    CHECK_NEAR(ctx, v.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);

    // 自由缩放状态下最小化/恢复：保持视口中心对应图像点 (2000,1500)。
    Viewport freeView;
    setupT05(freeView);
    freeView.zoomTo(1.0, 900.0, 600.0);
    CHECK_NEAR(ctx, freeView.x(), -1100.0, 1e-9);
    CHECK_NEAR(ctx, freeView.y(), -900.0, 1e-9);
    freeView.onViewportChanged(0.0, 0.0);
    CHECK_NEAR(ctx, freeView.viewportW(), 0.0, 0.0);
    CHECK(ctx, allFinite(freeView));
    freeView.onViewportChanged(1800.0, 1200.0);
    CHECK_NEAR(ctx, freeView.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, freeView.x(), -1100.0, 1e-9);
    CHECK_NEAR(ctx, freeView.y(), -900.0, 1e-9);
    const Point restored = freeView.sourceFromCanvas(900.0, 600.0);
    CHECK_NEAR(ctx, restored.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, restored.y, 1500.0, 1e-9);
    checkNoBlank(ctx, freeView);

    // fit 模式下最小化/恢复：恢复后按新视口重新适应。
    Viewport fitView;
    setupT05(fitView);
    fitView.onViewportChanged(0.0, 0.0);
    CHECK_NEAR(ctx, fitView.viewportW(), 0.0, 0.0);
    CHECK(ctx, allFinite(fitView));
    fitView.onViewportChanged(900.0, 600.0);
    CHECK_NEAR(ctx, fitOf(fitView), 0.2, 1e-12);
    CHECK_NEAR(ctx, fitView.scale(), 0.2, 1e-12);
    CHECK_NEAR(ctx, fitView.x(), 50.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, fitView.fitMode());
    checkNoBlank(ctx, fitView);
}

void testViewportChangeKeepsCenter(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    v.zoomTo(1.0, 900.0, 600.0);
    const Point before = v.sourceFromCanvas(900.0, 600.0);
    CHECK_NEAR(ctx, before.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, before.y, 1500.0, 1e-9);

    // 视口变小：中心仍对应 (2000,1500)。
    v.onViewportChanged(1600.0, 1000.0);
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), -1200.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -1000.0, 1e-9);
    Point center = v.sourceFromCanvas(800.0, 500.0);
    CHECK_NEAR(ctx, center.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 1500.0, 1e-9);
    checkNoBlank(ctx, v);

    // setViewport 走同一规则：视口变大仍保持中心图像点。
    v.setViewport(2400.0, 1800.0);
    CHECK_NEAR(ctx, v.x(), -800.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -600.0, 1e-9);
    center = v.sourceFromCanvas(1200.0, 900.0);
    CHECK_NEAR(ctx, center.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 1500.0, 1e-9);
    checkNoBlank(ctx, v);

    // 视口比图还大：夹紧后图居中，中心图像点不变。
    v.onViewportChanged(5000.0, 4000.0);
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), 500.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 500.0, 1e-9);
    CHECK(ctx, !v.canPan());
    center = v.sourceFromCanvas(2500.0, 2000.0);
    CHECK_NEAR(ctx, center.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 1500.0, 1e-9);
    checkNoBlank(ctx, v);

    // 再缩小视口。
    v.onViewportChanged(3000.0, 2000.0);
    CHECK_NEAR(ctx, v.x(), -500.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -500.0, 1e-9);
    center = v.sourceFromCanvas(1500.0, 1000.0);
    CHECK_NEAR(ctx, center.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 1500.0, 1e-9);
    checkNoBlank(ctx, v);

    v.onViewportChanged(1000.0, 800.0);
    CHECK_NEAR(ctx, v.x(), -1500.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -1100.0, 1e-9);
    center = v.sourceFromCanvas(500.0, 400.0);
    CHECK_NEAR(ctx, center.x, 2000.0, 1e-9);
    CHECK_NEAR(ctx, center.y, 1500.0, 1e-9);
    checkNoBlank(ctx, v);

    // fit 模式：视口变化后重新适应并居中。
    Viewport fitView;
    setupT05(fitView);
    CHECK_NEAR(ctx, fitView.scale(), 0.4, 1e-12);
    fitView.onViewportChanged(900.0, 600.0);
    CHECK_NEAR(ctx, fitOf(fitView), 0.2, 1e-12);
    CHECK_NEAR(ctx, fitView.scale(), 0.2, 1e-12);
    CHECK_NEAR(ctx, fitView.x(), 50.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, fitView.fitMode());
    CHECK(ctx, !fitView.at100());
    checkNoBlank(ctx, fitView);

    fitView.onViewportChanged(4000.0, 3000.0);
    CHECK_NEAR(ctx, fitOf(fitView), 1.0, 1e-12);
    CHECK_NEAR(ctx, fitView.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, fitView.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, fitView.fitMode());
    CHECK(ctx, fitView.at100());
    checkNoBlank(ctx, fitView);

    fitView.onViewportChanged(8000.0, 6000.0);
    CHECK_NEAR(ctx, fitOf(fitView), 2.0, 1e-12);
    CHECK_NEAR(ctx, fitView.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, fitView.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, fitView.fitMode());
    CHECK(ctx, !fitView.at100());
    checkNoBlank(ctx, fitView);

    // 自由缩放后 fit() 重新进入适应模式。
    fitView.zoomTo(1.0, 4000.0, 3000.0);
    CHECK(ctx, !fitView.fitMode());
    CHECK(ctx, fitView.at100());
    fitView.fit();
    CHECK(ctx, fitView.fitMode());
    CHECK_NEAR(ctx, fitView.scale(), 2.0, 1e-12);
    CHECK_NEAR(ctx, fitView.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);
    CHECK(ctx, !fitView.at100());
}

void testSetImageReturnsToFit(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    v.zoomTo(1.0, 900.0, 600.0);
    CHECK(ctx, !v.fitMode());
    CHECK(ctx, v.at100());

    // 换图默认回到适应模式：1000x1000 放入 1800x1200，fit=1.2，显示 1200x1200，左右居中。
    v.setImage(1000.0, 1000.0);
    CHECK(ctx, v.fitMode());
    CHECK_NEAR(ctx, fitOf(v), 1.2, 1e-12);
    CHECK_NEAR(ctx, v.scale(), 1.2, 1e-12);
    CHECK_NEAR(ctx, v.x(), 300.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
    CHECK(ctx, !v.at100());
    checkNoBlank(ctx, v);

    // 同一张图再次设置也重新适应。
    v.zoomTo(2.0, 900.0, 600.0);
    v.setImage(1000.0, 1000.0);
    CHECK(ctx, v.fitMode());
    CHECK_NEAR(ctx, v.scale(), 1.2, 1e-12);
    CHECK_NEAR(ctx, v.x(), 300.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 0.0, 1e-9);
}

void testZoomLimitsAndReach100(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    // fit=0.4 → 下限 0.1、上限 6.4。
    v.zoomTo(0.0001, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 0.1, 1e-12);
    CHECK_NEAR(ctx, v.x(), 700.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), 450.0, 1e-9);
    CHECK(ctx, !v.fitMode());
    CHECK(ctx, !v.at100());
    checkNoBlank(ctx, v);

    v.zoomTo(100000.0, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 6.4, 1e-12);
    CHECK_NEAR(ctx, v.x(), -11900.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -9000.0, 1e-9);
    CHECK(ctx, !v.at100());
    checkNoBlank(ctx, v);

    // 上下限之后 100% 仍可达且锚定中心。
    v.zoomTo(1.0, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK(ctx, v.at100());
    CHECK_NEAR(ctx, v.x(), -1100.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -900.0, 1e-9);
    checkNoBlank(ctx, v);

    // fit=10（小图在大视口里被放大）：范围 [1,160]，100% 是下限且可达。
    Viewport small;
    small.setViewport(1000.0, 1000.0);
    small.setImage(100.0, 100.0);
    CHECK_NEAR(ctx, fitOf(small), 10.0, 1e-12);
    small.zoomTo(0.5, 500.0, 500.0);
    CHECK_NEAR(ctx, small.scale(), 1.0, 1e-12);
    CHECK(ctx, small.at100());
    CHECK_NEAR(ctx, small.x(), 450.0, 1e-9);
    CHECK_NEAR(ctx, small.y(), 450.0, 1e-9);
    CHECK(ctx, !small.fitMode());
    checkNoBlank(ctx, small);
    small.zoomTo(1000.0, 500.0, 500.0);
    CHECK_NEAR(ctx, small.scale(), 160.0, 1e-12);
    CHECK_NEAR(ctx, small.x(), -7500.0, 1e-9);
    CHECK_NEAR(ctx, small.y(), -7500.0, 1e-9);
    CHECK(ctx, !small.at100());
    checkNoBlank(ctx, small);
}

void testSnapAt100(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    v.zoomTo(1.0, 900.4, 600.6);
    CHECK_NEAR(ctx, v.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, v.x(), -1100.6, 1e-9);
    CHECK_NEAR(ctx, v.y(), -900.9, 1e-9);
    v.snapAt100();
    CHECK_NEAR(ctx, v.scale(), 1.0, 0.0);
    CHECK_NEAR(ctx, v.x(), -1101.0, 0.0);
    CHECK_NEAR(ctx, v.y(), -901.0, 0.0);
    CHECK(ctx, std::floor(v.x()) == v.x());
    CHECK(ctx, std::floor(v.y()) == v.y());
    CHECK(ctx, v.at100());
    checkNoBlank(ctx, v);

    // 接近 1（0.9995）也吸附到 1.0 并输出整数原点。
    v.zoomTo(0.9995, 900.0, 600.0);
    CHECK(ctx, !v.at100());
    v.snapAt100();
    CHECK_NEAR(ctx, v.scale(), 1.0, 0.0);
    CHECK(ctx, std::floor(v.x()) == v.x());
    CHECK(ctx, std::floor(v.y()) == v.y());
    CHECK(ctx, v.at100());
    checkNoBlank(ctx, v);

    // 与 App 调用门限一致：|scale-1| < 0.004 内都吸附（1.0035）。
    v.zoomTo(1.0035, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 1.0035, 1e-12);
    CHECK(ctx, !v.at100());
    v.snapAt100();
    CHECK_NEAR(ctx, v.scale(), 1.0, 0.0);
    CHECK(ctx, v.at100());
    CHECK(ctx, std::floor(v.x()) == v.x());
    CHECK(ctx, std::floor(v.y()) == v.y());
    checkNoBlank(ctx, v);

    // 1.01 不算“接近 1”，snapAt100 不改动。
    v.zoomTo(1.01, 900.0, 600.0);
    CHECK_NEAR(ctx, v.scale(), 1.01, 1e-12);
    v.snapAt100();
    CHECK_NEAR(ctx, v.scale(), 1.01, 1e-12);
    CHECK(ctx, !v.at100());

    // 适应模式且远离 1 时不动。
    Viewport fitView;
    setupT05(fitView);
    fitView.snapAt100();
    CHECK_NEAR(ctx, fitView.scale(), 0.4, 1e-12);
    CHECK_NEAR(ctx, fitView.x(), 100.0, 1e-9);
    CHECK_NEAR(ctx, fitView.y(), 0.0, 1e-9);

    // 100% 且图比视口窄、居中落在半像素上：原点对齐整数物理像素，且不露出额外空白。
    Viewport small;
    small.setViewport(1001.0, 600.0);
    small.setImage(1000.0, 600.0);
    CHECK_NEAR(ctx, small.scale(), 1.0, 1e-12);
    CHECK_NEAR(ctx, small.x(), 0.5, 1e-9);
    CHECK_NEAR(ctx, small.y(), 0.0, 1e-9);
    CHECK(ctx, small.at100());
    small.snapAt100();
    CHECK_NEAR(ctx, small.scale(), 1.0, 0.0);
    CHECK_NEAR(ctx, small.x(), 1.0, 0.0);
    CHECK_NEAR(ctx, small.y(), 0.0, 0.0);
    CHECK(ctx, std::floor(small.x()) == small.x());
    CHECK(ctx, std::floor(small.y()) == small.y());
    checkNoBlank(ctx, small);

    // 100% 小图完全居中且已是整数时不改变位置。
    Viewport centered;
    centered.setViewport(1000.0, 800.0);
    centered.setImage(200.0, 100.0);
    centered.zoomTo(1.0, 500.0, 400.0);
    centered.snapAt100();
    CHECK_NEAR(ctx, centered.scale(), 1.0, 0.0);
    CHECK_NEAR(ctx, centered.x(), 400.0, 0.0);
    CHECK_NEAR(ctx, centered.y(), 350.0, 0.0);
}

void testCanvasAndVisibleRect(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    Point outside = v.sourceFromCanvas(0.0, 0.0);
    CHECK_NEAR(ctx, outside.x, -250.0, 1e-9);
    CHECK_NEAR(ctx, outside.y, 0.0, 1e-9);
    Point mappedBack = v.canvasFromSource(outside.x, outside.y);
    CHECK_NEAR(ctx, mappedBack.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, mappedBack.y, 0.0, 1e-9);

    v.zoomTo(1.0, 900.0, 600.0);
    Rect rect = v.visibleSourceRect();
    CHECK_NEAR(ctx, rect.x, 1100.0, 1e-9);
    CHECK_NEAR(ctx, rect.y, 900.0, 1e-9);
    CHECK_NEAR(ctx, rect.w, 1800.0, 1e-9);
    CHECK_NEAR(ctx, rect.h, 1200.0, 1e-9);

    v.setOffset(0.0, 0.0);
    rect = v.visibleSourceRect();
    CHECK_NEAR(ctx, rect.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, rect.y, 0.0, 1e-9);
    CHECK_NEAR(ctx, rect.w, 1800.0, 1e-9);
    CHECK_NEAR(ctx, rect.h, 1200.0, 1e-9);

    v.setOffset(-2200.0, -1800.0);
    rect = v.visibleSourceRect();
    CHECK_NEAR(ctx, rect.x, 2200.0, 1e-9);
    CHECK_NEAR(ctx, rect.y, 1800.0, 1e-9);
    CHECK_NEAR(ctx, rect.w, 1800.0, 1e-9);
    CHECK_NEAR(ctx, rect.h, 1200.0, 1e-9);

    v.setOffset(-1100.0, -900.0);
    rect = v.visibleSourceRect();
    CHECK_NEAR(ctx, rect.x, 1100.0, 1e-9);
    CHECK_NEAR(ctx, rect.y, 900.0, 1e-9);
    CHECK_NEAR(ctx, rect.w, 1800.0, 1e-9);
    CHECK_NEAR(ctx, rect.h, 1200.0, 1e-9);

    // 200% 时可见源区域缩小一半。
    v.zoomTo(2.0, 900.0, 600.0);
    CHECK_NEAR(ctx, v.x(), -3100.0, 1e-9);
    CHECK_NEAR(ctx, v.y(), -2400.0, 1e-9);
    rect = v.visibleSourceRect();
    CHECK_NEAR(ctx, rect.x, 1550.0, 1e-9);
    CHECK_NEAR(ctx, rect.y, 1200.0, 1e-9);
    CHECK_NEAR(ctx, rect.w, 900.0, 1e-9);
    CHECK_NEAR(ctx, rect.h, 600.0, 1e-9);

    // 小图适应时可见源区域为整图。
    Viewport small;
    small.setViewport(1000.0, 800.0);
    small.setImage(200.0, 100.0);
    rect = small.visibleSourceRect();
    CHECK_NEAR(ctx, rect.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, rect.y, 0.0, 1e-9);
    CHECK_NEAR(ctx, rect.w, 200.0, 1e-9);
    CHECK_NEAR(ctx, rect.h, 100.0, 1e-9);

    // 无图或无视口时可见源区域为零矩形。
    Viewport empty;
    Rect none = empty.visibleSourceRect();
    CHECK_NEAR(ctx, none.x, 0.0, 0.0);
    CHECK_NEAR(ctx, none.y, 0.0, 0.0);
    CHECK_NEAR(ctx, none.w, 0.0, 0.0);
    CHECK_NEAR(ctx, none.h, 0.0, 0.0);
    empty.setImage(400.0, 300.0);
    none = empty.visibleSourceRect();
    CHECK_NEAR(ctx, none.w, 0.0, 0.0);
    CHECK_NEAR(ctx, none.h, 0.0, 0.0);
    empty.setViewport(800.0, 600.0);
    none = empty.visibleSourceRect();
    CHECK_NEAR(ctx, none.x, 0.0, 1e-9);
    CHECK_NEAR(ctx, none.y, 0.0, 1e-9);
    CHECK_NEAR(ctx, none.w, 400.0, 1e-9);
    CHECK_NEAR(ctx, none.h, 300.0, 1e-9);
}

void testOverflowFlags(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    CHECK(ctx, !v.overflowsHorizontally());
    CHECK(ctx, !v.overflowsVertically());
    CHECK(ctx, !v.canPan());
    v.zoomTo(0.8, 900.0, 600.0);
    CHECK(ctx, v.overflowsHorizontally());
    CHECK(ctx, v.overflowsVertically());
    CHECK(ctx, v.canPan());
    v.fit();
    CHECK(ctx, !v.overflowsHorizontally());
    CHECK(ctx, !v.overflowsVertically());
    CHECK(ctx, !v.canPan());
    v.zoomTo(1.0, 900.0, 600.0);
    CHECK(ctx, v.overflowsHorizontally());
    CHECK(ctx, v.overflowsVertically());
    CHECK(ctx, v.canPan());

    // 只在一个方向溢出：4000x1000 放入 1800x1200，fit=0.45。
    Viewport wide;
    wide.setViewport(1800.0, 1200.0);
    wide.setImage(4000.0, 1000.0);
    CHECK_NEAR(ctx, fitOf(wide), 0.45, 1e-12);
    CHECK_NEAR(ctx, wide.x(), 0.0, 1e-9);
    CHECK_NEAR(ctx, wide.y(), 375.0, 1e-9);
    CHECK(ctx, !wide.overflowsHorizontally());
    CHECK(ctx, !wide.overflowsVertically());
    CHECK(ctx, !wide.canPan());
    wide.zoomTo(0.5, 900.0, 600.0);
    CHECK_NEAR(ctx, wide.scale(), 0.5, 1e-12);
    CHECK(ctx, wide.overflowsHorizontally());
    CHECK(ctx, !wide.overflowsVertically());
    CHECK(ctx, wide.canPan());
    checkNoBlank(ctx, wide);
}

void testReset(testing::Context& ctx) {
    Viewport v;
    setupT05(v);
    v.zoomTo(2.0, 900.0, 600.0);
    v.reset();
    CHECK(ctx, !v.hasImage());
    CHECK(ctx, !v.hasViewport());
    CHECK(ctx, v.fitMode());
    CHECK_NEAR(ctx, v.scale(), 1.0, 0.0);
    CHECK_NEAR(ctx, v.x(), 0.0, 0.0);
    CHECK_NEAR(ctx, v.y(), 0.0, 0.0);
    CHECK_NEAR(ctx, fitOf(v), 0.0, 0.0);
    CHECK(ctx, !v.at100());
    v.setViewport(1800.0, 1200.0);
    v.setImage(4000.0, 3000.0);
    CHECK_NEAR(ctx, v.scale(), 0.4, 1e-12);
    CHECK_NEAR(ctx, v.x(), 100.0, 1e-9);
}

} // namespace

void runViewportTests(testing::Context& ctx) {
    testZoomAxisReference(ctx);
    testFitLimitsAndClamp(ctx);
    testT05Reference(ctx);
    testNonCenterAnchors(ctx);
    testEdgeClamping(ctx);
    testPanNoBlank(ctx);
    testSmallImageEnlargeFit(ctx);
    testHugeImage(ctx);
    testZeroSizesAndMinimize(ctx);
    testViewportChangeKeepsCenter(ctx);
    testSetImageReturnsToFit(ctx);
    testZoomLimitsAndReach100(ctx);
    testSnapAt100(ctx);
    testCanvasAndVisibleRect(ctx);
    testOverflowFlags(ctx);
    testReset(ctx);
}
