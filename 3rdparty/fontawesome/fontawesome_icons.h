#pragma once

// Font Awesome 6 Free Solid 子集字体的图标码点(休眠,暂不启用)。
// 启用方法与字体加载示例见同目录 README.md;字体族名不要写死,
// 用 QFontDatabase::addApplicationFont 后取
// applicationFontFamilies(id).first()。
// 许可:字体 OFL 1.1、图标 CC BY 4.0,见 LICENSE-FontAwesome.txt。

namespace fontawesome {

// 子集字体在 Qt 资源中的路径(包含 fontawesome.pri 后可用)
inline constexpr const char* kFontResourcePath =
    ":/fontawesome/fa-solid-subset.ttf";

namespace icon {

inline constexpr char16_t kMagnifyingGlass = 0xF002;
inline constexpr char16_t kUser = 0xF007;
inline constexpr char16_t kCheck = 0xF00C;
inline constexpr char16_t kXmark = 0xF00D;
inline constexpr char16_t kGear = 0xF013;
inline constexpr char16_t kClock = 0xF017;
inline constexpr char16_t kDownload = 0xF019;
inline constexpr char16_t kArrowsRotate = 0xF021;
inline constexpr char16_t kTag = 0xF02B;
inline constexpr char16_t kCircleXmark = 0xF057;
inline constexpr char16_t kCircleCheck = 0xF058;
inline constexpr char16_t kCircleInfo = 0xF05A;
inline constexpr char16_t kArrowUp = 0xF062;
inline constexpr char16_t kMinus = 0xF068;
inline constexpr char16_t kChevronDown = 0xF078;
inline constexpr char16_t kCircleArrowDown = 0xF0AB;
inline constexpr char16_t kGlobe = 0xF0AC;
inline constexpr char16_t kFilter = 0xF0B0;
inline constexpr char16_t kSitemap = 0xF0E8;
inline constexpr char16_t kCircle = 0xF111;
inline constexpr char16_t kCodeBranch = 0xF126;
inline constexpr char16_t kPuzzlePiece = 0xF12E;
inline constexpr char16_t kEllipsis = 0xF141;
inline constexpr char16_t kDatabase = 0xF1C0;
inline constexpr char16_t kSliders = 0xF1DE;
inline constexpr char16_t kPlug = 0xF1E6;
inline constexpr char16_t kTrash = 0xF1F8;
inline constexpr char16_t kHeartPulse = 0xF21E;
inline constexpr char16_t kRotateRight = 0xF2F9;
inline constexpr char16_t kUpRightFromSquare = 0xF35D;
inline constexpr char16_t kShieldHalved = 0xF3ED;
inline constexpr char16_t kBookOpen = 0xF518;
inline constexpr char16_t kDiagramProject = 0xF542;
inline constexpr char16_t kChartColumn = 0xE0E3;

}  // namespace icon
}  // namespace fontawesome
