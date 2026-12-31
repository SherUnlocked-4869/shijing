#pragma once

#include <cstdint>
#include <string>

// 拾景照片元数据读取：真实 EXIF / XMP / ICC 元数据（WIC 只读查询）。
// 由图片信息面板/顶部信息使用；缺失项一律留空，绝不猜测或以文件系统时间代替。
//
// 用法：
//   auto meta = shijing::imaging::readPhotoMetadata(path);
//   if (!meta.fNumber.empty()) { /* 显示 meta.fNumber，例如 L"f/2.8" */ }
namespace shijing::imaging {

struct PhotoMetadataInfo {
    // WIC 成功打开解码器与首帧（文件是 WIC 可识别的图片）时为 true；为 false 时其余字段均为空。
    bool valid = false;
    // 至少从 EXIF/XMP/ICC 读到一项拍摄相关信息（见下方字符串字段，不含仅由像素格式推导的 bitDepth）。
    bool available = false;

    // 拍摄时间，格式固定为 "YYYY-MM-DD HH:MM:SS"。
    // 优先级：EXIF DateTimeOriginal(36867) > DateTimeDigitized(36868) > IFD0 DateTime(306) > System.Photo.DateTaken。
    // 直接来自 EXIF 的文本按原样展示，不做时区换算；最后的 System.Photo.DateTaken 回退（通常来自 XMP）
    // 由 WIC 以 UTC FILETIME 返回，这里换算为当前系统时区的本地时间。
    // 只来自图片内部元数据；解析失败/全零日期留空；绝不读取文件修改时间。
    std::wstring dateTaken;
    // 相机厂商 / 型号，保留元数据原始字符串（仅去除首尾空白与压缩空白），不拼接、不猜测。
    std::wstring cameraMake;
    std::wstring cameraModel;
    // 镜头型号（EXIF LensModel 42036 或 XMP 的对应属性）。
    std::wstring lensModel;

    // 以下均为可直接展示的格式化字符串：
    std::wstring fNumber;         // "f/2.8"
    std::wstring exposureTime;    // "1/125 s"（分数快门）或 "2 s"
    std::wstring iso;             // "ISO 100"
    std::wstring focalLength;     // "35 mm"
    std::wstring focalLength35mm; // 等效 35mm 焦距，例如 "50 mm"

    // 色彩空间：优先嵌入 ICC 描述（映射到 sRGB / Adobe RGB / Display P3 / DCI-P3 / ProPhoto RGB / Rec. 2020 等；
    // 未知描述保留原始 ICC 描述文本），其次 EXIF ColorSpace（1=sRGB、2=Adobe RGB、0xFFFF=未校准）。
    std::wstring colorSpace;
    // 每通道位深，由 WIC 帧像素格式推导；不适用于索引色/打包格式时为空。例："8 位/通道"、"16 位/通道"。
    std::wstring bitDepth;
    std::uint32_t bitsPerChannel = 0; // bitDepth 的数值形式；0 表示未知或不适用。

    // 是否有任何可展示的字段（含仅 bitDepth 的情况）。
    bool hasAnything() const { return available || !bitDepth.empty(); }
};

// 可在任意线程调用（包括未初始化 COM 的后台线程）：
//  * 内部调用 CoInitializeEx(COINIT_MULTITHREADED)，并在成功初始化时配对 CoUninitialize；
//    若线程已以其它套间模式初始化（RPC_E_CHANGED_MODE，例如 WinUI UI 线程），沿用现有套间继续查询。
//  * 纯只读：只以 GENERIC_READ 打开并查询，不修改文件，不写缓存/日志，不保留 COM/WIC 对象或静态状态。
//  * 不抛异常：路径不存在、无权限、格式不支持、元数据损坏等任何失败都返回默认构造的空结构（valid=false）。
//  * 单次调用只做元数据查询（不解码像素），约毫秒级；建议始终在工作线程调用，避免阻塞 UI。
//
// 已知限制（按格式/容器尽力而为，读不到的字段留空，不影响其余字段）：
//  * PNG：本机 WIC 的 PNG 解码器不解析 eXIf 块（仅作为不透明数据暴露），因此 PNG 内嵌 EXIF 读不到；
//    PNG 的位深仍可从像素格式推导，带 ICC 时也可读到色彩空间。
//  * 多帧/多页文件（多页 TIFF、动画 GIF/WebP/APNG 等）只读取首帧/默认帧的元数据。
//  * XMP 不直接解析 XML：仅当 WIC 的照片元数据策略把属性映射到 System.Photo.* / System.Image.*
//    时才能读到（JPEG 的 XMP 已验证可读日期、相机、镜头、F 值、曝光时间、ISO、焦距）。
//  * EXIF Interoperability 索引（R98/R03）不读取；无 ICC 且 ColorSpace=0xFFFF 的 Adobe RGB 会显示为 "未校准"。
PhotoMetadataInfo readPhotoMetadata(const std::wstring& path);

} // namespace shijing::imaging