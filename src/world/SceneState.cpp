#include "cg/network/CgConnection.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/core/LegacyNoOp.hpp"
#include "cg/scene/character_select/CharacterSelectScene.hpp"
#include "cg/script/LuaRuntime.hpp"
#include "../scene/login/LoginSavedState.hpp"
#include "cg/render/Font.hpp"
#include "cg/ui/HitTest.hpp"
#include "../platform/StartupNative.hpp"
#include "cg/world/SceneState.hpp"
#include "cg/text/Encoding.hpp"

#include "../scene/character_select/CharacterSelectState.hpp"
#include "../scene/character_select/CharacterSelectSceneState.hpp"
#include "../scene/login/LoginMessageDependencies.hpp"
#include "../scene/login/LoginInputDependencies.hpp"
#include "../scene/login/LoginRequestDependencies.hpp"
#include "../scene/login/LoginSceneDependencies.hpp"
#include "../ui/WindowRuntimeState.hpp"
#include "cg/input/Input.hpp"
#include "cg/world/Blacklist.hpp"
#include "cg/world/GuildState.hpp"
#include "cg/scene/login/LoginMessage.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/network/NetworkRuntime.hpp"
#include "cg/platform/CommandOptions.hpp"
#include "cg/platform/LegacyCryptInt.hpp"
#include "cg/platform/LegacyCursor.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/Palette.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicAlloc.hpp"
#include "cg/resource/ResourcePaths.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "../Yobi/base.hpp"
#include "cg/ui/WindowRuntime.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/world/GameTime.hpp"
#include "../platform/MainLoopDependencies.hpp"
#include "../platform/MapEffectMath.hpp"

#include "cg/audio/LegacyAudio.hpp"
#include "AlbumState.hpp"
#include "BattleState.hpp"
#include "ChatHistory.hpp"
#include "MailState.hpp"
#include "PetTechniqueRecord.hpp"
#include <format>
#include "PlayerState.hpp"
#include "WorldMapState.hpp"
#include "WorldObjectState.hpp"
#include "WorldUpdateDependencies.hpp"

#include <ctime>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <direct.h>
#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1、0x0053BC41、0x0053BCCD、0x0053C680、0x0053C8B3、0x0053CFDC；直接沿MSVC文件流。 // 原格式化／扫描接口：0x0053B304、0x0053CADC；直接沿MSVC CRT。
#include <cstdlib> // 原CRT接口：0x0053C649、0x0053C654、0x0053BFC0、0x0053BEC0、0x0053BE40；原参数／返回合同由直接调用承接。
#include <cstring>
#include <new>
#include "cg/tweaks/ClientTweaks.hpp" // personal-tweaks
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cg::world {

// NSM01：固定映射与尺寸不复制到会话；图号仍沿原入口按两段顺序初始化。
static std::int32_t gMapGraphicNumbersC35010[65536] {};
static constexpr detail::AutoMapWindowSize gAutoMapWindowSizes55DA94[3] {{107, 107}, {54, 54}, {27, 27}};
static_assert(sizeof(gMapGraphicNumbersC35010) == 0x40000);

void InitializeWorldMapCryptStorage(session::ClientSession& session)
{
    auto& crypt = session.WorldScene().map.crypt;
    if (!crypt) {
        crypt = std::make_unique<WorldMapCryptRuntimeState>();
    }
}

// 原51EF80四种初始化的共同网格写序，不在此修改阶段/计数或消费随机数。
static void InitializeTileTransitionGrid(
    TileTransitionState& tile, const std::int32_t state, const bool aboveScreen)
{
    auto& gTileTransitionStateFF27B8 = tile.state;
    auto& gTileTransitionSpeedFF46C4 = tile.speed;
    auto& gTileTransitionSourceYFF47E4 = tile.sourceY;
    auto& gTileTransitionYFF0D7C = tile.y;
    auto& gTileTransitionXFF265C = tile.x;
    auto& gTileTransitionSourceXFF0E7C = tile.sourceX;
    for (std::int32_t row = 0; row < 8; ++row) {
        const std::int32_t first = row * 8;
        const std::int32_t y = row * 60;
        std::fill_n(gTileTransitionStateFF27B8.begin() + first, 8, state);
        std::fill_n(gTileTransitionSpeedFF46C4.begin() + first, 8, 0);
        std::fill_n(gTileTransitionSourceYFF47E4.begin() + first, 8, y);
        std::fill_n(gTileTransitionYFF0D7C.begin() + first, 8, aboveScreen ? -60 : y);
        for (std::int32_t column = 0; column < 8; ++column) {
            const std::int32_t index = first + column;
            const std::int32_t x = column * 80;
            gTileTransitionXFF265C[index] = x;
            gTileTransitionSourceXFF0E7C[index] = x;
        }
    }
}

// 原__ftol先截断为S64，再消费低S32；4535B0另取低S16坐标。
static std::int32_t TruncateTransitionCoordinate(const double value)
{
    return static_cast<std::int32_t>(static_cast<std::int64_t>(value));
}

// R09：转场沿640x480计算，仅在复制时换算到同尺寸的Temp／Back。
// Clipped保原S16裁剪入口；Direct保原S32直接复制及资源失败边界。
enum class TransitionCopyMode {
    Clipped,
    Direct,
};

static void DrawTransitionRectangle(
    const std::int32_t x, const std::int32_t y,
    const std::array<std::int32_t, 4>& rectangle, render::TextureSurface* const source,
    const TransitionCopyMode copyMode = TransitionCopyMode::Clipped)
{
    const std::int32_t width = render::GetCpuSurfaceWidth();
    const std::int32_t height = render::GetCpuSurfaceHeight();
    const auto scaleX = [width](const std::int32_t coordinate) {
        return static_cast<std::int32_t>(static_cast<std::int64_t>(coordinate) * width / 640);
    };
    const auto scaleY = [height](const std::int32_t coordinate) {
        return static_cast<std::int32_t>(static_cast<std::int64_t>(coordinate) * height / 480);
    };
    std::array<std::int32_t, 4> actualRectangle {
        scaleX(rectangle[0]), scaleY(rectangle[1]),
        scaleX(rectangle[2]), scaleY(rectangle[3])
    };
    if (copyMode == TransitionCopyMode::Clipped) {
        static_cast<void>(render::BlitSurfaceToBack_4535B0(
            static_cast<std::int16_t>(scaleX(x)), static_cast<std::int16_t>(scaleY(y)),
            actualRectangle, source));
    } else {
        static_cast<void>(render::BlitSurfaceRectangleToBack(
            scaleX(x), scaleY(y), actualRectangle, source));
    }
}

static_assert(sizeof(decltype(RotationState::table)) == 0x190);

// IWT01：磁盘记录仅在存取边界构造，布局继续固定为80H/3C00CH。
struct AlbumDiskRecord {
    std::uint8_t used; // +00：记录存在标记。
    std::uint8_t mark1; // +01：详情第一图标索引，消费时解释为S8。
    std::uint8_t mark2; // +02：详情第二图标索引，消费时解释为S8。
    std::uint8_t tribe; // +03：种族索引，消费时解释为S8。
    std::int32_t number; // +04：协议编号。
    std::int32_t imageNo; // +08：预览图号。
    std::array<std::int32_t, 5> ratings; // +0C：五组评级。
    std::array<std::int32_t, 4> attributes; // +20：四项属性，战斗匹配只判断非零。
    std::int32_t value30; // +30：详情独立显示值，具体业务名称未证。
    std::array<char, 17> name; // +34：原编码名称及NUL。
    std::array<std::array<char, 29>, 2> description; // +45：两行原编码说明。
    std::uint8_t fresh; // +7F：新记录标记。
};

static_assert(std::is_standard_layout_v<AlbumDiskRecord>);
static_assert(std::is_trivially_copyable_v<AlbumDiskRecord>);
static_assert(sizeof(AlbumDiskRecord) == 0x80);
static_assert(alignof(AlbumDiskRecord) == 4);
static_assert(offsetof(AlbumDiskRecord, used) == 0x0);
static_assert(offsetof(AlbumDiskRecord, mark1) == 0x1);
static_assert(offsetof(AlbumDiskRecord, mark2) == 0x2);
static_assert(offsetof(AlbumDiskRecord, tribe) == 0x3);
static_assert(offsetof(AlbumDiskRecord, number) == 0x4);
static_assert(offsetof(AlbumDiskRecord, imageNo) == 0x8);
static_assert(offsetof(AlbumDiskRecord, ratings) == 0xC);
static_assert(offsetof(AlbumDiskRecord, attributes) == 0x20);
static_assert(offsetof(AlbumDiskRecord, value30) == 0x30);
static_assert(offsetof(AlbumDiskRecord, name) == 0x34);
static_assert(offsetof(AlbumDiskRecord, description) == 0x45);
static_assert(offsetof(AlbumDiskRecord, fresh) == 0x7F);

struct AlbumDiskStorage {
    std::array<char, 4> signature; // +00：CCA及NUL。
    std::array<std::int32_t, 2> versions; // +04：两角色的回复版本。
    std::array<AlbumDiskRecord, 2 * 960> records; // +0C：两组连续记录。
};
static_assert(std::is_standard_layout_v<AlbumDiskStorage>);
static_assert(std::is_trivially_copyable_v<AlbumDiskStorage>);
static_assert(offsetof(AlbumDiskStorage, signature) == 0);
static_assert(offsetof(AlbumDiskStorage, versions) == 4);
static_assert(offsetof(AlbumDiskStorage, records) == 0x0C);
static_assert(sizeof(AlbumDiskStorage) == 0x3C00C);
static_assert(alignof(AlbumDiskStorage) == 4);

// 内部相册不再与磁盘结构共享内存布局。
struct AlbumStorage {
    std::array<char, 4> signature; // 文件格式魔数，不是显示文本。
    std::array<std::int32_t, 2> versions;
    std::array<AlbumRecord, 2 * 960> records;
};

// ABS01：图鉴业务每批最多20条，收齐本批dM后才发送下一批。
constexpr std::size_t kAlbumRequestBatchSize = 20;
struct AlbumSynchronization {
    network::CgConnection* connection = nullptr; // 非拥有，仅与回调来源核对。
    platform::ConnectionId connectionId = 0; // 绑定本轮会话，重连后不续发。
    std::int16_t selected {-1}; // 本轮角色槽。
    std::int32_t version = 0; // 全部收齐后才发布的目标版本。
    std::vector<std::int32_t> requests; // 掩码生成的完整编号列表。
    std::size_t nextRequest = 0; // 下一批起点。
    std::vector<std::int32_t> waiting; // 本批尚未收到的编号，最多20项。
    std::optional<std::pair<std::int32_t, std::string>> deferredMask; // 本批收齐后处理最新Ilz。
    std::uint64_t generation = 0; // 清理后递增，旧回调不能修改新任务。
};
namespace detail {
struct AlbumRuntimeData {
    AlbumStorage storage {};
    AlbumSynchronization synchronization {};
};
} // namespace detail

AlbumRuntimeState::AlbumRuntimeState() : data(std::make_unique<detail::AlbumRuntimeData>()) {}
AlbumRuntimeState::~AlbumRuntimeState() = default;

// 初始化、角色图鉴加载/清空及任务结束共用；序号不随状态清空归零。
static void ResetAlbumSynchronization(session::ClientSession& session)
{
    const auto generation = session.WorldScene().album.data->synchronization.generation + 1;
    session.WorldScene().album.data->synchronization = {};
    session.WorldScene().album.data->synchronization.generation = generation;
}

static void DecodeAlbumStorage(session::ClientSession& session, const AlbumDiskStorage& disk)
{
    session.WorldScene().album.data->storage.signature = disk.signature;
    session.WorldScene().album.data->storage.versions = disk.versions;
    for (std::size_t i = 0; i < disk.records.size(); ++i) {
        const auto& source = disk.records[i];
        auto& target = session.WorldScene().album.data->storage.records[i];
        target.used = source.used;
        target.mark1 = source.mark1;
        target.mark2 = source.mark2;
        target.tribe = source.tribe;
        target.number = source.number;
        target.imageNo = source.imageNo;
        target.ratings = source.ratings;
        target.attributes = source.attributes;
        target.value30 = source.value30;
        target.fresh = source.fresh;
        target.name = text::FromGbkWide(source.name.data());
        for (std::size_t line = 0; line < source.description.size(); ++line)
            target.description[line] = text::FromGbkWide(source.description[line].data());
    }
}

static void EncodeAlbumStorage(session::ClientSession& session, AlbumDiskStorage& disk)
{
    disk.signature = session.WorldScene().album.data->storage.signature;
    disk.versions = session.WorldScene().album.data->storage.versions;
    for (std::size_t i = 0; i < disk.records.size(); ++i) {
        const auto& source = session.WorldScene().album.data->storage.records[i];
        auto& target = disk.records[i];
        target.used = source.used;
        target.mark1 = source.mark1;
        target.mark2 = source.mark2;
        target.tribe = source.tribe;
        target.number = source.number;
        target.imageNo = source.imageNo;
        target.ratings = source.ratings;
        target.attributes = source.attributes;
        target.value30 = source.value30;
        target.fresh = source.fresh;
        text::StoreGbk(target.name.data(), target.name.size(), source.name);
        for (std::size_t line = 0; line < source.description.size(); ++line)
            text::StoreGbk(target.description[line].data(), target.description[line].size(), source.description[line]);
    }
}

// 借用唯一相册记录；index从0开始，selected保持原S16符号扩展。
static AlbumRecord* AlbumRecordAt(session::ClientSession& session, const std::int32_t index, const std::int16_t selected)
{
    const std::ptrdiff_t record = index + static_cast<std::ptrdiff_t>(selected) * 960;
    return session.WorldScene().album.data->storage.records.data() + record;
}

static constexpr std::array<std::int32_t, 6> kAllowedMapFloors {
    59000,
    59001,
    59100,
    37623,
    37619,
    37631,
};

// 原 0x5541F4；IsMapDriftEffectAllowed_4493C0 按原顺序匹配的四项地图楼层表。
static constexpr std::array<std::int32_t, 4> kMapFloors5541F4 {
    59000,
    59001,
    37623,
    37619,
};

// YAN01：本地动画表，按495FE0提示及索引命名；相邻协议表中的30／31保持独立。
static constexpr std::array<std::int32_t, 18> kEmoteLocalActions584B6C { // 原常量参考：0x00584B6C。
    cg::yobi::CharacterAnimation_Sit,
    cg::yobi::CharacterAnimation_Stand,
    cg::yobi::CharacterAnimation_Wave,
    cg::yobi::CharacterAnimation_Walk,
    cg::yobi::CharacterAnimation_Nod,
    cg::yobi::CharacterAnimation_Down,
    cg::yobi::CharacterAnimation_Joy,
    cg::yobi::CharacterAnimation_Attack,
    cg::yobi::CharacterAnimation_Angry,
    cg::yobi::CharacterAnimation_Guard,
    cg::yobi::CharacterAnimation_Sad,
    cg::yobi::CharacterAnimation_Damage,
    cg::yobi::CharacterAnimation_Throw,
    cg::yobi::CharacterAnimation_Cast,
    cg::yobi::CharacterAnimation_Scissors,
    cg::yobi::CharacterAnimation_Run,
    cg::yobi::CharacterAnimation_Paper,
    cg::yobi::CharacterAnimation_Rock,
};
static constexpr std::array<std::int32_t, 18> kEmoteProtocolActions584BB4 { // 原常量参考：0x00584BB4。
    11, 31, 12, 30, 16, 10, 13, 5, 14, 9, 15, 8, 7, 6, 18, 3, 19, 17,
};

struct DirectionDelta {
    std::int16_t x;
    std::int16_t y;
};

// 原 .data [0x55D9DC,0x55D9FC)：八组可写的方向 W16 分量。
static std::array<DirectionDelta, 8> gDirectionDeltas55D9DC {{ // 原全局：0x0055D9DC。
    {0, -1}, {1, -1}, {1, 0}, {1, 1},
    {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
}};




static constexpr wchar_t kCutReadMode554920[] = L"rb"; // 原常量参考：0x00554920。

static constexpr wchar_t kCutCaption5536B8[] = L"确认"; // 原常量参考：0x005536B8。
static constexpr wchar_t kCutMessage55DE20[] = // 原常量参考：0x0055DE20。
    L"要检视FAQ吗？";
static constexpr wchar_t kCutCaption55DE30[] = L"档案错误"; // 原常量参考：0x0055DE30。

// 原 468520 路径与 4687B0 创建模式；与命令行 mapfolder: 配置无关。
static constexpr wchar_t kMapPathPrefix[] = L"map";
static constexpr wchar_t kMapReadMode[] = L"rb";
static constexpr char kUnknownText554590[] = "???"; // 原常量参考：0x00554590。

// 原 55DAAC/55DBAC；两表各 256 项，原始内容分别为逐位反转与 0x1021 多项式表。
static constexpr std::array<std::uint8_t, 256> kMapBitReverse55DAAC { // 原常量参考：0x0055DAAC。
    0x00u, 0x80u, 0x40u, 0xC0u, 0x20u, 0xA0u, 0x60u, 0xE0u, 0x10u, 0x90u, 0x50u, 0xD0u, 0x30u, 0xB0u, 0x70u, 0xF0u,
    0x08u, 0x88u, 0x48u, 0xC8u, 0x28u, 0xA8u, 0x68u, 0xE8u, 0x18u, 0x98u, 0x58u, 0xD8u, 0x38u, 0xB8u, 0x78u, 0xF8u,
    0x04u, 0x84u, 0x44u, 0xC4u, 0x24u, 0xA4u, 0x64u, 0xE4u, 0x14u, 0x94u, 0x54u, 0xD4u, 0x34u, 0xB4u, 0x74u, 0xF4u,
    0x0Cu, 0x8Cu, 0x4Cu, 0xCCu, 0x2Cu, 0xACu, 0x6Cu, 0xECu, 0x1Cu, 0x9Cu, 0x5Cu, 0xDCu, 0x3Cu, 0xBCu, 0x7Cu, 0xFCu,
    0x02u, 0x82u, 0x42u, 0xC2u, 0x22u, 0xA2u, 0x62u, 0xE2u, 0x12u, 0x92u, 0x52u, 0xD2u, 0x32u, 0xB2u, 0x72u, 0xF2u,
    0x0Au, 0x8Au, 0x4Au, 0xCAu, 0x2Au, 0xAAu, 0x6Au, 0xEAu, 0x1Au, 0x9Au, 0x5Au, 0xDAu, 0x3Au, 0xBAu, 0x7Au, 0xFAu,
    0x06u, 0x86u, 0x46u, 0xC6u, 0x26u, 0xA6u, 0x66u, 0xE6u, 0x16u, 0x96u, 0x56u, 0xD6u, 0x36u, 0xB6u, 0x76u, 0xF6u,
    0x0Eu, 0x8Eu, 0x4Eu, 0xCEu, 0x2Eu, 0xAEu, 0x6Eu, 0xEEu, 0x1Eu, 0x9Eu, 0x5Eu, 0xDEu, 0x3Eu, 0xBEu, 0x7Eu, 0xFEu,
    0x01u, 0x81u, 0x41u, 0xC1u, 0x21u, 0xA1u, 0x61u, 0xE1u, 0x11u, 0x91u, 0x51u, 0xD1u, 0x31u, 0xB1u, 0x71u, 0xF1u,
    0x09u, 0x89u, 0x49u, 0xC9u, 0x29u, 0xA9u, 0x69u, 0xE9u, 0x19u, 0x99u, 0x59u, 0xD9u, 0x39u, 0xB9u, 0x79u, 0xF9u,
    0x05u, 0x85u, 0x45u, 0xC5u, 0x25u, 0xA5u, 0x65u, 0xE5u, 0x15u, 0x95u, 0x55u, 0xD5u, 0x35u, 0xB5u, 0x75u, 0xF5u,
    0x0Du, 0x8Du, 0x4Du, 0xCDu, 0x2Du, 0xADu, 0x6Du, 0xEDu, 0x1Du, 0x9Du, 0x5Du, 0xDDu, 0x3Du, 0xBDu, 0x7Du, 0xFDu,
    0x03u, 0x83u, 0x43u, 0xC3u, 0x23u, 0xA3u, 0x63u, 0xE3u, 0x13u, 0x93u, 0x53u, 0xD3u, 0x33u, 0xB3u, 0x73u, 0xF3u,
    0x0Bu, 0x8Bu, 0x4Bu, 0xCBu, 0x2Bu, 0xABu, 0x6Bu, 0xEBu, 0x1Bu, 0x9Bu, 0x5Bu, 0xDBu, 0x3Bu, 0xBBu, 0x7Bu, 0xFBu,
    0x07u, 0x87u, 0x47u, 0xC7u, 0x27u, 0xA7u, 0x67u, 0xE7u, 0x17u, 0x97u, 0x57u, 0xD7u, 0x37u, 0xB7u, 0x77u, 0xF7u,
    0x0Fu, 0x8Fu, 0x4Fu, 0xCFu, 0x2Fu, 0xAFu, 0x6Fu, 0xEFu, 0x1Fu, 0x9Fu, 0x5Fu, 0xDFu, 0x3Fu, 0xBFu, 0x7Fu, 0xFFu
};

static constexpr std::array<std::uint16_t, 256> kMapCrcTable55DBAC { // 原常量参考：0x0055DBAC。
    0x0000u, 0x1021u, 0x2042u, 0x3063u, 0x4084u, 0x50A5u, 0x60C6u, 0x70E7u, 0x8108u, 0x9129u, 0xA14Au, 0xB16Bu, 0xC18Cu, 0xD1ADu, 0xE1CEu, 0xF1EFu,
    0x1231u, 0x0210u, 0x3273u, 0x2252u, 0x52B5u, 0x4294u, 0x72F7u, 0x62D6u, 0x9339u, 0x8318u, 0xB37Bu, 0xA35Au, 0xD3BDu, 0xC39Cu, 0xF3FFu, 0xE3DEu,
    0x2462u, 0x3443u, 0x0420u, 0x1401u, 0x64E6u, 0x74C7u, 0x44A4u, 0x5485u, 0xA56Au, 0xB54Bu, 0x8528u, 0x9509u, 0xE5EEu, 0xF5CFu, 0xC5ACu, 0xD58Du,
    0x3653u, 0x2672u, 0x1611u, 0x0630u, 0x76D7u, 0x66F6u, 0x5695u, 0x46B4u, 0xB75Bu, 0xA77Au, 0x9719u, 0x8738u, 0xF7DFu, 0xE7FEu, 0xD79Du, 0xC7BCu,
    0x48C4u, 0x58E5u, 0x6886u, 0x78A7u, 0x0840u, 0x1861u, 0x2802u, 0x3823u, 0xC9CCu, 0xD9EDu, 0xE98Eu, 0xF9AFu, 0x8948u, 0x9969u, 0xA90Au, 0xB92Bu,
    0x5AF5u, 0x4AD4u, 0x7AB7u, 0x6A96u, 0x1A71u, 0x0A50u, 0x3A33u, 0x2A12u, 0xDBFDu, 0xCBDCu, 0xFBBFu, 0xEB9Eu, 0x9B79u, 0x8B58u, 0xBB3Bu, 0xAB1Au,
    0x6CA6u, 0x7C87u, 0x4CE4u, 0x5CC5u, 0x2C22u, 0x3C03u, 0x0C60u, 0x1C41u, 0xEDAEu, 0xFD8Fu, 0xCDECu, 0xDDCDu, 0xAD2Au, 0xBD0Bu, 0x8D68u, 0x9D49u,
    0x7E97u, 0x6EB6u, 0x5ED5u, 0x4EF4u, 0x3E13u, 0x2E32u, 0x1E51u, 0x0E70u, 0xFF9Fu, 0xEFBEu, 0xDFDDu, 0xCFFCu, 0xBF1Bu, 0xAF3Au, 0x9F59u, 0x8F78u,
    0x9188u, 0x81A9u, 0xB1CAu, 0xA1EBu, 0xD10Cu, 0xC12Du, 0xF14Eu, 0xE16Fu, 0x1080u, 0x00A1u, 0x30C2u, 0x20E3u, 0x5004u, 0x4025u, 0x7046u, 0x6067u,
    0x83B9u, 0x9398u, 0xA3FBu, 0xB3DAu, 0xC33Du, 0xD31Cu, 0xE37Fu, 0xF35Eu, 0x02B1u, 0x1290u, 0x22F3u, 0x32D2u, 0x4235u, 0x5214u, 0x6277u, 0x7256u,
    0xB5EAu, 0xA5CBu, 0x95A8u, 0x8589u, 0xF56Eu, 0xE54Fu, 0xD52Cu, 0xC50Du, 0x34E2u, 0x24C3u, 0x14A0u, 0x0481u, 0x7466u, 0x6447u, 0x5424u, 0x4405u,
    0xA7DBu, 0xB7FAu, 0x8799u, 0x97B8u, 0xE75Fu, 0xF77Eu, 0xC71Du, 0xD73Cu, 0x26D3u, 0x36F2u, 0x0691u, 0x16B0u, 0x6657u, 0x7676u, 0x4615u, 0x5634u,
    0xD94Cu, 0xC96Du, 0xF90Eu, 0xE92Fu, 0x99C8u, 0x89E9u, 0xB98Au, 0xA9ABu, 0x5844u, 0x4865u, 0x7806u, 0x6827u, 0x18C0u, 0x08E1u, 0x3882u, 0x28A3u,
    0xCB7Du, 0xDB5Cu, 0xEB3Fu, 0xFB1Eu, 0x8BF9u, 0x9BD8u, 0xABBBu, 0xBB9Au, 0x4A75u, 0x5A54u, 0x6A37u, 0x7A16u, 0x0AF1u, 0x1AD0u, 0x2AB3u, 0x3A92u,
    0xFD2Eu, 0xED0Fu, 0xDD6Cu, 0xCD4Du, 0xBDAAu, 0xAD8Bu, 0x9DE8u, 0x8DC9u, 0x7C26u, 0x6C07u, 0x5C64u, 0x4C45u, 0x3CA2u, 0x2C83u, 0x1CE0u, 0x0CC1u,
    0xEF1Fu, 0xFF3Eu, 0xCF5Du, 0xDF7Cu, 0xAF9Bu, 0xBFBAu, 0x8FD9u, 0x9FF8u, 0x6E17u, 0x7E36u, 0x4E55u, 0x5E74u, 0x2E93u, 0x3EB2u, 0x0ED1u, 0x1EF0u
};

// 原 0x55BAE0 的可写八字节区，正文六字节、NUL 后保留零填充。
static constexpr wchar_t gText55BAE0[] = L"登出中";

// 原 0x55DF10：可写 F64 字面值表，供 LookupSineDegrees_46F930 查表；不重算三角函数。
static std::array<double, 360> gAngleTable55DF10 {
#include "SceneAngleTable55DF10.inc"
};

// 原 .data [0x55EA50,0x55EC58)：65 项可写 F64，十六进制浮点字面值精确保留原位型。
static std::array<double, 65> gAngleTable55EA50 { // 原全局：0x0055EA50；供 GetVectorAngleDegrees_46F970 插值。
    0x0.0p+0, 0x1.ca543f1c75819p-1, 0x1.ca379b77c02b0p+0, 0x1.5785f06f69446p+1,
    0x1.c9c55000c953ap+1, 0x1.1de5eedcc20d5p+2, 0x1.56c5d63886595p+2, 0x1.8f7b84db9c737p+2,
    0x1.c800431bde82dp+2, 0x1.0026bd6e8af81p+3, 0x1.1c2e5bc87db2bp+3, 0x1.3813dd97f62b7p+3,
    0x1.53d436b8f9b13p+3, 0x1.6f6c7863beec4p+3, 0x1.8ad9ccfaeff5cp+3, 0x1.a6197c3d68406p+3,
    0x1.c128e71476af9p+3, 0x1.dc059641f6449p+3, 0x1.f6ad2999567dcp+3, 0x1.088eb24a6a876p+4,
    0x1.15aa161e4f766p+4, 0x1.22a7c286f8ad2p+4, 0x1.2f86ca89fc6dap+4, 0x1.3c46530058149p+4,
    0x1.48e58f7121ab5p+4, 0x1.5563c64345cffp+4, 0x1.61c04c8bc9cd4p+4, 0x1.6dfa8826aa8ebp+4,
    0x1.7a11eeaa6d267p+4, 0x1.8606045baf534p+4, 0x1.91d65d3996fa8p+4, 0x1.9d829cfdd2285p+4,
    0x1.a90a72ead9275p+4, 0x1.b46d9f0a1be2bp+4, 0x1.bfabecedd4845p+4, 0x1.cac535c9e6688p+4,
    0x1.d5b95c4220360p+4, 0x1.e088509bf9c63p+4, 0x1.eb3210be9424ep+4, 0x1.f5b69ec2ce465p+4,
    0x1.000b063e07a29p+5, 0x1.052839042d8c3p+5, 0x1.0a32f87ad080bp+5, 0x1.0f2b599aa6091p+5,
    0x1.14117481b21c4p+5, 0x1.18e56605ee569p+5, 0x1.1da74d9c6b053p+5, 0x1.22574e65bea0cp+5,
    0x1.26f58d1526d8bp+5, 0x1.2b8232096787dp+5, 0x1.2ffd6733ebbfdp+5, 0x1.34675a31a4bdcp+5,
    0x1.38c03925bb7b7p+5, 0x1.3d0833c60029fp+5, 0x1.413f7ced91687p+5, 0x1.456646f156191p+5,
    0x1.497cc63f14120p+5, 0x1.4d83315d701dap+5, 0x1.5179bd4067cf2p+5, 0x1.5560a2877ee4ep+5,
    0x1.5938183f91e64p+5, 0x1.5d005681ecd4bp+5, 0x1.60b996fa82e88p+5, 0x1.646411c2a0232p+5,
    0x1.6800000000000p+5,
};

static_assert(kMapBitReverse55DAAC[1] == 0x80u);
static_assert(kMapCrcTable55DBAC[1] == 0x1021u);
static_assert(sizeof(gAngleTable55DF10) == 2880);
static_assert(sizeof(gAngleTable55EA50) == 520);
static_assert(sizeof(gDirectionDeltas55D9DC) == 32);


const std::wstring& GetMapName_9DAD30(session::ClientSession& session) noexcept
{
    return session.WorldScene().map.name;
}

void ClearMapName_9DAD30(session::ClientSession& session) noexcept
{
    session.WorldScene().map.name.clear();
}

// 原函数：0x0051BEF0。
void ResumePlayerAfterObservation_51BEF0(session::ClientSession& session) noexcept
{
    session.WorldScene().player->flags18C &= 0xFF7FFFFFu;
}



// SLC01：原51C410只判断S32索引0..4；已证八调用只消费低W8结果。
bool IsValidPetIndex_51C410(const std::int32_t index) noexcept
{
    return index >= 0 && index < 5;
}

std::int32_t ReadRippleGateOnce(session::ClientSession& session)
{
    return static_cast<std::int32_t>(session.WorldScene().map.crypt->rippleGate);
}

// 原函数：0x00448240。
std::int32_t IsMapFloorAllowed_448240(session::ClientSession& session) noexcept
{
    const std::int32_t mapFloor = session.WorldScene().map.floor;
    if (mapFloor >= 40000 && mapFloor <= 41999) {
        return 1;
    }
    for (const std::int32_t allowedFloor : kAllowedMapFloors) {
        if (mapFloor == allowedFloor) {
            return 1;
        }
    }
    return 0;
}

// 原 sub_4493C0@[0x4493C0, 0x4493F2)；先判断闭区间，再按原表顺序匹配。
std::int32_t IsMapDriftEffectAllowed_4493C0(session::ClientSession& session) noexcept
{
    const std::int32_t mapFloor = session.WorldScene().map.floor;
    if (mapFloor >= 40000 && mapFloor <= 40999) {
        return 1;
    }
    for (const std::int32_t allowedFloor : kMapFloors5541F4) {
        if (mapFloor == allowedFloor) {
            return 1;
        }
    }
    return 0;
}

// 原函数：0x0046CE30。
float* ProjectWorldToScreen_46CE30(session::ClientSession& session,
    const float worldX,
    const float worldY,
    float* const outX,
    float* const outY) noexcept
{
    return platform::Cg2dProjectWorldToScreenX87(
        worldX, worldY, outX, outY,
        &session.WorldScene().map.projectionReferenceXBits, &session.WorldScene().map.projectionReferenceYBits);
}

// 原函数：0x0046CE80。
float* ProjectScreenToWorld_46CE80(session::ClientSession& session,
    const float screenX, const float screenY,
    float* const outX, float* const outY) noexcept
{
    return platform::Cg2dProjectScreenToWorldX87(
        screenX, screenY, outX, outY,
        &session.WorldScene().map.projectionReferenceXBits, &session.WorldScene().map.projectionReferenceYBits);
}

// 原函数：0x0051C770。
std::int32_t SetCurrentSceneType(session::ClientSession& session, std::int32_t sceneType)
{
    session.WorldScene().sceneState = 0;
    session.WorldScene().sceneType = sceneType;
    return sceneType;
}

// 原函数：0x0051C790。
std::int32_t SetCurrentSceneTypeAndState(session::ClientSession& session, std::int32_t sceneType, std::int32_t sceneState)
{
    session.WorldScene().sceneType = sceneType;
    session.WorldScene().sceneState = sceneState;
    return sceneType;
}

// 原函数：0x0051C7B0。
std::int32_t SetPendingSceneType(session::ClientSession& session, std::int32_t sceneType)
{
    session.WorldScene().pendingSceneState = 0;
    session.WorldScene().pendingSceneType = sceneType;
    return sceneType;
}

// 原函数：0x00468FF0。
std::uint32_t CopyWorldProjectionState_468FF0(session::ClientSession& session)
{
    const std::uint32_t a = session.WorldScene().map.projectionSourceA;
    const std::uint32_t b = session.WorldScene().map.projectionSourceB;
    const std::uint32_t c = session.WorldScene().map.projectionSourceC;
    session.WorldScene().map.projectionSnapshotA = a;
    const std::uint32_t d = session.WorldScene().map.projectionSourceD;
    session.WorldScene().map.projectionSnapshotB = b;
    session.WorldScene().map.projectionSnapshotC = c;
    session.WorldScene().map.projectionSnapshotD = d;
    return d;
}

// 原 [46FB20,46FB45)：仅消费一次所属会话 RAND，生产表时不重置消费游标。
std::int32_t InitializeRotationTable_46FB20(session::ClientSession& session)
{
    auto& rotation = session.WorldScene().rotation;
    std::int32_t index = platform::Rand16() % 100;
    for (std::int32_t value = 0; value < 100; ++value) {
        rotation.table[static_cast<std::size_t>(index)] = value;
        ++index;
        if (index >= 100) {
            index = 0;
        }
    }
    return 100;
}

// 原 455C70 跳入独占尾块 [46FB50,46FB74)：先清状态，再推进游标。
std::int32_t NextRotationValue_455C70(session::ClientSession& session)
{
    session.WorldScene().movement.targetInputAndDrawOverride = 0;
    auto& rotation = session.WorldScene().rotation;
    const std::int32_t value =
        rotation.table[static_cast<std::size_t>(rotation.cursor)];
    const std::int32_t next = rotation.cursor + 1;
    rotation.cursor = next;
    if (next >= 100) {
        rotation.cursor = 0;
    }
    return value;
}

// 原函数：0x00518C20。
std::uint32_t InitializeAlbum_518C20(session::ClientSession& session)
{
    ResetAlbumSynchronization(session);
    session.WorldScene().album.data->storage.signature = {};
    session.WorldScene().album.data->storage.versions = {};
    for (auto& record : session.WorldScene().album.data->storage.records) record = {};
    session.WorldScene().album.data->storage.signature = std::to_array("CCA");
    return 4;
}

 // 原全局：0x0073ECD0。


namespace detail {

// 原[518780,518865)：ANP01改读完整快照及控制字节；错误先关闭，长度不符调用同源保存。
void LoadAlbumData_518780(session::ClientSession& session)
{
    ResetAlbumSynchronization(session);
    const auto* const directory = login::detail::ReadSelectedSavedDirectory(session);
    if (directory[0] == L'\0') return;
    auto* const encoded = static_cast<std::uint8_t*>(
        std::malloc(0x78018));
    auto* const decoded = static_cast<std::uint8_t*>(
        std::malloc(0x78018));
    const auto path = std::format(L"{}\\album.dat", directory);
    std::FILE* const stream =
        _wfopen(path.c_str(), L"rb");
    if (stream == nullptr) {
        SaveAlbumData_5186A0(session);
    } else {
        const std::uint32_t count =
            static_cast<std::uint32_t>(std::fread(encoded, 1, sizeof(AlbumDiskStorage) + 1, stream));
        // 原5187EA/5187F0读取flags低U8并测试20H错误位。
        if (std::ferror(stream) != 0) {
            static_cast<void>(std::fclose(stream));
            std::free(encoded);
            std::free(decoded);
            return;
        }
        static_cast<void>(std::fclose(stream));
        std::int32_t decodedBytes;
        static_cast<void>(login::detail::DecodeLegacyBytes_52D460(
            encoded, static_cast<std::int32_t>(count), 0, decoded, &decodedBytes));
        if (decodedBytes == 0x3C00C) {
            auto disk = std::make_unique<AlbumDiskStorage>();
            std::memcpy(disk.get(), decoded, sizeof(*disk));
            DecodeAlbumStorage(session, *disk);
        } else {
            SaveAlbumData_5186A0(session);
        }
    }
    std::free(encoded);
    std::free(decoded);
}

// 原[518870,518A36)：相册记录更新，分行调用后重读角色而不固定首记录地址。
void UpdateAlbumEntry_518870(
    network::CgConnection& connection, const std::int32_t number, const std::int32_t imageNo,
    const std::int32_t mark1, const std::int32_t mark2, const std::int32_t tribe,
    const std::int32_t value0C, const std::int32_t value10, const std::int32_t value14,
    const std::int32_t value18, const std::int32_t value1C, const std::int32_t value20,
    const std::int32_t value24, const std::int32_t value28, const std::int32_t value2C,
    const std::int32_t value30, char* const text, const char* const name)
{
    if (number < 1 || number > std::bit_cast<std::int32_t>(resource::gAlbumEntryLimit_D2D5FC)) {
        return;
    }
    const std::int32_t index = number - 1;
    AlbumRecord* record = AlbumRecordAt(connection.Owner(), index, connection.LoginRequests().selectedCharacterIndex);
    const bool added = record->used == 0;
    record->used = 1;
    record->number = number;
    record->imageNo = imageNo;
    record->mark1 = static_cast<std::uint8_t>(mark1);
    record->mark2 = static_cast<std::uint8_t>(mark2);
    record->tribe = static_cast<std::uint8_t>(tribe);
    record->ratings = {value0C, value10, value14, value18, value1C};
    record->attributes = {value20, value24, value28, value2C};
    record->value30 = value30;
    input::UnescapeLegacyTextAndNotify_52D2F0(text);
    std::int16_t selected = connection.LoginRequests().selectedCharacterIndex;
    for (std::int32_t line = 0; line < 2; ++line) {
        auto& destination = AlbumRecordAt(connection.Owner(), index, selected)->description[line];
        char bytes[29]{}; // 协议行按原28字节容量提取后解码。
        const std::int32_t result = input::ExtractLegacyLine_503AB0(
            bytes, 29, text, line, 28);
        destination = cg::text::FromGbkWide(bytes);
        selected = connection.LoginRequests().selectedCharacterIndex;
        if (result == 0) {
            AlbumRecordAt(connection.Owner(), index, selected)->description[line].clear();
        }
    }
    const char* const displayedName = std::strlen(name) > 16 ? "???" : name;
    record = AlbumRecordAt(connection.Owner(), index, selected);
    record->name = cg::text::FromGbkWide(displayedName);
    record->fresh = static_cast<std::uint8_t>(added);
    SaveAlbumData_5186A0(connection.Owner());
}

// ABS01：仅在上批收齐后调用；最后一批完成才发布同步版本。
static void SendNextAlbumBatch(network::CgConnection& connection)
{
    auto& sync = connection.Owner().WorldScene().album.data->synchronization;
    if (sync.connection != &connection || sync.connectionId != connection.Id()
        || sync.selected != connection.LoginRequests().selectedCharacterIndex || !connection.IoEnabled()) {
        ResetAlbumSynchronization(connection.Owner());
        return;
    }
    if (!sync.waiting.empty()) {
        return;
    }
    if (sync.nextRequest == sync.requests.size()) {
        connection.Owner().WorldScene().album.data->storage.versions[sync.selected] = sync.version;
        ResetAlbumSynchronization(connection.Owner());
        SaveAlbumData_5186A0(connection.Owner());
        return;
    }

    const auto count = std::min(kAlbumRequestBatchSize, sync.requests.size() - sync.nextRequest);
    const auto* const first = sync.requests.data() + sync.nextRequest;
    sync.waiting.assign(first, first + count);
    sync.nextRequest += count;
    const auto generation = sync.generation;
    const auto result = connection.RequestAlbumEntries(sync.waiting.data(),
        static_cast<std::int32_t>(count));
    if (sync.generation != generation) {
        return; // 发送Hook已清理或替换任务，旧调用不再修改状态。
    }
    if (result != network::SendResult::Queued
        || sync.connectionId != connection.Id()
        || sync.selected != connection.LoginRequests().selectedCharacterIndex || !connection.IoEnabled()) {
        ResetAlbumSynchronization(connection.Owner());
    }
}

// 原[518A40,518BD5)：保留掩码扫描；ABS01改为每批20条并在全部回复后写版本。
void SynchronizeAlbumEntryMask_518A40(network::CgConnection& connection,
    const std::int32_t version, const char* const payload)
{
    auto& sync = connection.Owner().WorldScene().album.data->synchronization;
    if (sync.connection != &connection || sync.connectionId != connection.Id()
        || sync.selected != connection.LoginRequests().selectedCharacterIndex || !connection.IoEnabled()) {
        ResetAlbumSynchronization(connection.Owner());
    }
    if (!sync.waiting.empty()) {
        sync.deferredMask = std::make_pair(version, std::string(payload));
        return; // 持有字节副本，收齐本批后再处理最新掩码。
    }

    std::vector<std::int32_t> requests;
    std::int32_t limit = std::bit_cast<std::int32_t>(resource::gAlbumEntryLimit_D2D5FC);
    std::int32_t groups = limit >> 5;
    if ((static_cast<std::uint8_t>(limit) & 0x20u) != 0) {
        ++groups;
    }
    std::int32_t index = 0;
    std::int32_t field = 1;
    std::int32_t mask;
    for (std::int32_t group = 0; group < groups && index < limit; ++group) {
        const std::int32_t ordinal = field++;
        if (network::ParseDelimitedIntegerStatus_52CFF0(payload, '|', ordinal, &mask) > 1) {
            break;
        }
        limit = std::bit_cast<std::int32_t>(resource::gAlbumEntryLimit_D2D5FC);
        std::int16_t selected = connection.LoginRequests().selectedCharacterIndex;
        std::uint32_t bit = 1;
        for (std::int32_t position = 0; position < 32 && index < limit; ++position) {
            AlbumRecord* const record = AlbumRecordAt(connection.Owner(), index, selected);
            if ((static_cast<std::uint32_t>(mask) & bit) != 0) {
                bool request = record->used == 0;
                if (!request) {
                    const std::int32_t previousVersion = connection.Owner().WorldScene().album.data->storage.versions[selected];
                    request = previousVersion < version;
                }
                if (request) {
                    requests.push_back(index + 1);
                    limit = std::bit_cast<std::int32_t>(resource::gAlbumEntryLimit_D2D5FC);
                    selected = connection.LoginRequests().selectedCharacterIndex;
                }
            } else {
                record->used = 0;
            }
            ++index;
            bit <<= 1;
        }
    }
    const auto networkSession = connection.CaptureSession();
    ResetAlbumSynchronization(connection.Owner());
    sync.connection = &connection;
    sync.connectionId = connection.Id();
    sync.selected = connection.LoginRequests().selectedCharacterIndex;
    sync.version = version;
    sync.requests = std::move(requests);
    if (sync.requests.empty()) {
        // 保留空列表kza 0；仅在成功入队后发布版本。
        const auto generation = sync.generation;
        const auto result = connection.RequestAlbumEntries(nullptr, 0);
        if (sync.generation != generation) {
            return;
        }
        if (result != network::SendResult::Queued) {
            ResetAlbumSynchronization(connection.Owner());
            return;
        }
    }
    SendNextAlbumBatch(connection);
}

} // namespace detail


namespace detail {


static void ClearMapEffectAction(cg::yobi::YobiAction* const action)
{
    if (action == nullptr) {
        return;
    }
    cg::yobi::MarkDeath(action);
    MapEffectRecord* record = action->ownerSession->WorldScene().mapEffects.active;
    action->ownerSession->WorldScene().mapEffects.scene.actionC8A764 = nullptr;
    while (record != nullptr) {
        if (record->kind == 8) {
            record->kind = 6;
            return;
        }
        record = record->next;
    }
}

// 原函数：0x0046E2A0。
MapEffectRecord* InitializeMapEffectPool_46E2A0(session::ClientSession& session)
{
    session.WorldScene().mapEffects.free = &session.WorldScene().mapEffects.records[0];
    session.WorldScene().mapEffects.records[0].prev = nullptr;
    for (std::size_t index = 0; index + 1 < session.WorldScene().mapEffects.records.size(); ++index) {
        MapEffectRecord* const current = &session.WorldScene().mapEffects.records[index];
        MapEffectRecord* const next = &session.WorldScene().mapEffects.records[index + 1];
        current->next = next;
        next->prev = current;
    }
    MapEffectRecord* const last = &session.WorldScene().mapEffects.records.back();
    last->next = nullptr;
    session.WorldScene().mapEffects.active = nullptr;

    session.WorldScene().mapEffects.scene.valueC8A73E = 0;
    session.WorldScene().mapEffects.scene.valueC8A742 = 0;
    session.WorldScene().mapEffects.scene.valueC8A744 &= 0xFFFF0000u;
    session.WorldScene().mapEffects.scene.valueC8A748 = 0;
    session.WorldScene().mapEffects.scene.value55DE98 = 0xFFFFu;
    session.WorldScene().mapEffects.scene.valueC8A74A = 0;
    session.WorldScene().mapEffects.scene.valueC8A74C = 1;
    session.WorldScene().mapEffects.scene.valueC8A74E = 0;
    session.WorldScene().mapEffects.scene.valueC8A750 = 0;
    session.WorldScene().mapEffects.scene.valueC8A752 = 0;
    session.WorldScene().mapEffects.scene.valueC8A754 = 0;
    session.WorldScene().mapEffects.scene.valueC8A756 = 0;
    session.WorldScene().mapEffects.scene.valueC8A758 = 0;
    session.WorldScene().mapEffects.scene.valueC8A75C = 0;
    return last;
}

// 原函数：0x0046E340。
MapEffectRecord* AcquireMapEffectRecord_46E340(session::ClientSession& session)
{
    MapEffectRecord* const record = session.WorldScene().mapEffects.free;
    if (record == nullptr) {
        return record;
    }

    MapEffectRecord* const nextFree = record->next;
    session.WorldScene().mapEffects.free = nextFree;
    if (nextFree != nullptr) {
        nextFree->prev = nullptr;
    }
    MapEffectRecord* const activeHead = session.WorldScene().mapEffects.active;
    record->prev = nullptr;
    record->next = activeHead;
    MapEffectRecord* const currentActiveHead = session.WorldScene().mapEffects.active;
    if (currentActiveHead != nullptr) {
        currentActiveHead->prev = record;
    }
    session.WorldScene().mapEffects.active = record;
    return record;
}

// 原函数：0x0046E390。
MapEffectRecord* ReleaseMapEffectRecord_46E390(session::ClientSession& session, MapEffectRecord* const record)
{
    if (record == nullptr) {
        return record;
    }

    MapEffectRecord* const prev = record->prev;
    if (prev != nullptr) {
        prev->next = record->next;
    }
    MapEffectRecord* const next = record->next;
    if (next != nullptr) {
        next->prev = record->prev;
    }
    if (session.WorldScene().mapEffects.active == record) {
        session.WorldScene().mapEffects.active = record->next;
    }
    MapEffectRecord* const freeHead = session.WorldScene().mapEffects.free;
    record->prev = nullptr;
    record->next = freeHead;
    session.WorldScene().mapEffects.free = record;
    record->kind = 0;
    return record;
}

// 原函数：0x0046E3E0。
std::uintptr_t __cdecl OffsetMapEffectForPlayerDirection_46E3E0(session::ClientSession& session, std::int32_t* const x, std::int32_t* const y)
{
    const std::int16_t direction =
        std::bit_cast<std::int16_t>(session.WorldScene().mapEffects.scene.value55DE98);
    switch (direction) {
    case 0:
        ++*x;
        ++*y;
        return reinterpret_cast<std::uintptr_t>(y);
    case 1:
        *y += 2;
        return reinterpret_cast<std::uintptr_t>(y);
    case 2:
        --*x;
        ++*y;
        return reinterpret_cast<std::uintptr_t>(y);
    case 3:
        *x -= 2;
        return reinterpret_cast<std::uintptr_t>(x);
    case 4:
        --*x;
        --*y;
        return reinterpret_cast<std::uintptr_t>(y);
    case 5:
        *y -= 2;
        return reinterpret_cast<std::uintptr_t>(y);
    case 6:
        ++*x;
        --*y;
        return reinterpret_cast<std::uintptr_t>(y);
    case 7:
        *x += 2;
        return reinterpret_cast<std::uintptr_t>(x);
    default:
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(direction));
    }
}

static void ApplyMapEffectDirection(session::ClientSession& session, MapEffectRecord& record)
{
    // 原46E3E0单读方向；按触达轴读/算/写，见CAC09。
    const std::int16_t direction =
        std::bit_cast<std::int16_t>(session.WorldScene().mapEffects.scene.value55DE98);
    switch (direction) {
    case 0:
        record.x += 1;
        record.y += 1;
        break;
    case 1:
        record.y += 2;
        break;
    case 2:
        record.x -= 1;
        record.y += 1;
        break;
    case 3:
        record.x -= 2;
        break;
    case 4:
        record.x -= 1;
        record.y -= 1;
        break;
    case 5:
        record.y -= 2;
        break;
    case 6:
        record.x += 1;
        record.y -= 1;
        break;
    case 7:
        record.x += 2;
        break;
    default:
        break;
    }
}

static MapEffectRecord* CreateMapEffectKind1AtZero(session::ClientSession& session)
{
    MapEffectRecord* const record = AcquireMapEffectRecord_46E340(session);
    if (record == nullptr) {
        return nullptr;
    }
    record->kind = 1;
    const std::int32_t randomX = platform::Rand16();
    record->y = 0;
    record->x = randomX % 840 - 200;
    const std::int32_t randomSpeed = platform::Rand16();
    record->value0C = 9;
    record->value08 = randomSpeed % 2 + 2;
    return record;
}

static void CreateMapEffectKind1(session::ClientSession& session)
{
    MapEffectRecord* const record = CreateMapEffectKind1AtZero(session);
    if (record == nullptr) {
        return;
    }
    const std::uint64_t tick = platform::ReadTickCount64();
    ++session.WorldScene().mapEffects.scene.valueC8A742;
    session.WorldScene().mapEffects.tickC8A734 = tick;
    record->y = static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(record->value0C));
}

// 46E6C0/46E940 共用初始载荷；tick、计数和 Y 尾写由各自调用者按原序处理。
static MapEffectRecord* CreateMapEffectKind2AtZero(session::ClientSession& session)
{
    MapEffectRecord* const record = AcquireMapEffectRecord_46E340(session);
    if (record == nullptr) {
        return nullptr;
    }
    record->kind = 2;
    const std::int32_t randomX = platform::Rand16();
    record->y = 0;
    record->x = randomX % 940 - 200;
    record->variant = static_cast<std::uint16_t>(platform::Rand16() % 2);
    const std::int32_t direction = platform::Rand16() % 2;
    if (direction == 0) {
        record->value08 = platform::Rand16() % 2;
        record->value0C = platform::Rand16() % 2 + 3;
    } else if (direction == 1) {
        record->value08 = 1;
        record->value0C = platform::Rand16() % 2 + 4;
    }
    return record;
}

static void CreateMapEffectKind2(session::ClientSession& session)
{
    MapEffectRecord* const record = CreateMapEffectKind2AtZero(session);
    if (record == nullptr) {
        return;
    }
    const std::uint64_t tick = platform::ReadTickCount64();
    ++session.WorldScene().mapEffects.scene.valueC8A748;
    session.WorldScene().mapEffects.tickC82250 = tick;
    record->y = static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(record->value0C));
}

static void CreateMapEffectKind4(session::ClientSession& session)
{
    MapEffectRecord* const record = AcquireMapEffectRecord_46E340(session);
    if (record == nullptr) {
        return;
    }
    record->kind = 4;
    const std::int32_t randomX = platform::Rand16();
    record->y = 0;
    record->x = randomX % 1240 - 100;
    record->variant = static_cast<std::uint16_t>(platform::Rand16() % 4);
    record->remaining = 4;
    const std::int32_t direction = platform::Rand16() % 2;
    if (direction == 0 || direction == 1) {
        record->value08 = static_cast<std::int32_t>(0xFFFFFFFFu);
        record->value0C = direction + 2;
    }
    const std::uint64_t tick = platform::ReadTickCount64();
    ++session.WorldScene().mapEffects.scene.valueC8A750;
    session.WorldScene().mapEffects.tickC8A730 = tick;
    record->y = static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(record->value0C));
}

// 原函数：0x0046E4E0。
void UpdateMapStreakParticles_46E4E0(session::ClientSession& session)
{
    const std::uint8_t started = session.WorldScene().mapEffects.startedC8224C;
    if ((started & 1u) == 0) {
        session.WorldScene().mapEffects.startedC8224C = static_cast<std::uint8_t>(started | 1u);
        session.WorldScene().mapEffects.tickC8A734 = platform::ReadTickCount64();
    }

    const std::uint32_t selected = session.WorldScene().sceneType == 10
        ? session.WorldScene().mapEffects.scene.valueC8A768
        : session.WorldScene().mapEffects.scene.valueC8A73E;
    const std::int16_t selectedLow =
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(selected));
    if (selectedLow != 0) {
        if (selectedLow >= 3) {
            const std::int32_t attempts = std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(selected * 4u - 8u));
            for (std::int32_t index = 0; index < attempts; ++index) {
                CreateMapEffectKind1(session);
            }
        } else {
            const std::uint64_t now = platform::ReadTickCount64();
            const std::int16_t interval = std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(51u - selected * 25u));
            const std::uint64_t deadline = session.WorldScene().mapEffects.tickC8A734
                + static_cast<std::uint64_t>(static_cast<std::int64_t>(interval));
            if (deadline < now) {
                CreateMapEffectKind1(session);
            }
        }
    }

    MapEffectRecord* record = session.WorldScene().mapEffects.active;
    while (record != nullptr) {
        if (record->kind == 1) {
            const std::int32_t velocityX = record->value08;
            const std::int32_t oldX = record->x;
            const std::int32_t velocityY = record->value0C;
            const std::int32_t oldY = record->y;
            const std::int32_t x = oldX + velocityX;
            const std::int32_t y = oldY + velocityY;
            record->x = x;
            record->y = y;
            ApplyMapEffectDirection(session, *record);
            const std::int32_t finalX = record->x;
            if (finalX >= platform::gWindowWidth
                || record->y >= platform::gWindowHeight) {
                MapEffectRecord* const next = record->next;
                ReleaseMapEffectRecord_46E390(session, record);
                --session.WorldScene().mapEffects.scene.valueC8A742;
                record = next;
                continue;
            }
        }
        record = record->next;
        session.WorldScene().mapEffects.scene.valueC8A73C = 1;
    }
}

// 原函数：0x0046E6C0。
void UpdateMapClusterParticles_46E6C0(session::ClientSession& session)
{
    const std::uint8_t started = session.WorldScene().mapEffects.startedC82240;
    if ((started & 1u) == 0) {
        session.WorldScene().mapEffects.startedC82240 = static_cast<std::uint8_t>(started | 1u);
        session.WorldScene().mapEffects.tickC82250 = platform::ReadTickCount64();
    }

    const std::uint16_t selected = static_cast<std::uint16_t>(
        session.WorldScene().sceneType == 10
            ? session.WorldScene().mapEffects.scene.valueC8A768 >> 16
            : session.WorldScene().mapEffects.scene.valueC8A744);
    const std::int16_t selectedLow = std::bit_cast<std::int16_t>(selected);
    if (selectedLow != 0) {
        if (selectedLow >= 3) {
            const std::int32_t attempts = std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(2u * selected - 4u));
            for (std::int32_t index = 0; index < attempts; ++index) {
                CreateMapEffectKind2(session);
            }
        } else {
            const std::uint64_t now = platform::ReadTickCount64();
            const std::int16_t interval = std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(51u - 25u * selected));
            const std::uint64_t deadline = session.WorldScene().mapEffects.tickC82250
                + static_cast<std::uint64_t>(static_cast<std::int64_t>(interval));
            if (deadline < now) {
                CreateMapEffectKind2(session);
            }
        }
    }

    MapEffectRecord* record = session.WorldScene().mapEffects.active;
    while (record != nullptr) {
        if (record->kind == 2) {
            const std::int32_t velocityX = record->value08;
            const std::int32_t oldX = record->x;
            const std::int32_t oldY = record->y;
            record->x = oldX + velocityX;
            const std::int32_t velocityY = record->value0C;
            record->y = oldY + velocityY;
            ApplyMapEffectDirection(session, *record);
            const std::int32_t finalX = record->x;
            if (finalX >= 740
                || record->y >= 480) {
                MapEffectRecord* const next = record->next;
                ReleaseMapEffectRecord_46E390(session, record);
                --session.WorldScene().mapEffects.scene.valueC8A748;
                record = next;
                continue;
            }
        }
        record = record->next;
        session.WorldScene().mapEffects.scene.valueC8A73C = 1;
    }
}

// 原函数：0x0046E940。
std::int32_t __cdecl AdvanceMapClusterParticlesCycles_46E940(
    session::ClientSession& session, std::int32_t cycles)
{
    const std::uint16_t selected = static_cast<std::uint16_t>(
        session.WorldScene().sceneType == 10
            ? session.WorldScene().mapEffects.scene.valueC8A768 >> 16
            : session.WorldScene().mapEffects.scene.valueC8A744);
    if (cycles <= 0) {
        return cycles;
    }

    const std::int16_t selectedLow = std::bit_cast<std::int16_t>(selected);
    std::int32_t streak = 0;
    do {
        if (selectedLow != 0) {
            if (selectedLow >= 3) {
                const std::int32_t attempts = std::bit_cast<std::int16_t>(
                    static_cast<std::uint16_t>(2u * selected - 4u));
                for (std::int32_t index = 0; index < attempts; ++index) {
                    if (CreateMapEffectKind2AtZero(session) != nullptr) {
                        streak = 0;
                        ++session.WorldScene().mapEffects.scene.valueC8A748;
                    }
                }
            } else {
                const std::int32_t threshold = std::bit_cast<std::int16_t>(
                    static_cast<std::uint16_t>(2u * (2u - selected)));
                if (streak >= threshold
                    && CreateMapEffectKind2AtZero(session) != nullptr) {
                    streak = 0;
                    ++session.WorldScene().mapEffects.scene.valueC8A748;
                }
            }
        }

        MapEffectRecord* record = session.WorldScene().mapEffects.active;
        while (record != nullptr) {
            if (record->kind == 2) {
                const std::int32_t velocityX = record->value08;
                const std::int32_t oldX = record->x;
                const std::int32_t velocityY = record->value0C;
                const std::int32_t oldY = record->y;
                record->x = oldX + velocityX;
                record->y = oldY + velocityY;
                ApplyMapEffectDirection(session, *record);
                const std::int32_t finalX = record->x;
                if (finalX >= 740
                    || record->y >= 480) {
                    MapEffectRecord* const next = record->next;
                    ReleaseMapEffectRecord_46E390(session, record);
                    --session.WorldScene().mapEffects.scene.valueC8A748;
                    record = next;
                    continue;
                }
            }
            record = record->next;
            session.WorldScene().mapEffects.scene.valueC8A73C = 1;
        }
        ++streak;
    } while (--cycles != 0);
    return cycles;
}

// 原函数：0x0046EBB0。
std::int32_t __cdecl AdvanceMapStreakParticlesCycles_46EBB0(
    session::ClientSession& session, std::int32_t cycles)
{
    const std::uint16_t selected = static_cast<std::uint16_t>(
        session.WorldScene().sceneType == 10
            ? session.WorldScene().mapEffects.scene.valueC8A768
            : session.WorldScene().mapEffects.scene.valueC8A73E);
    if (cycles <= 0) {
        return cycles;
    }

    const std::int16_t selectedLow = std::bit_cast<std::int16_t>(selected);
    do {
        if (selectedLow != 0) {
            if (selectedLow >= 3) {
                const std::int32_t attempts = std::bit_cast<std::int16_t>(
                    static_cast<std::uint16_t>(4u * selected - 8u));
                for (std::int32_t index = 0; index < attempts; ++index) {
                    if (CreateMapEffectKind1AtZero(session) != nullptr) {
                        ++session.WorldScene().mapEffects.scene.valueC8A742;
                    }
                }
            } else {
                const std::int16_t threshold = std::bit_cast<std::int16_t>(
                    static_cast<std::uint16_t>(2u * (2u - selected)));
                if (threshold <= 0
                    && CreateMapEffectKind1AtZero(session) != nullptr) {
                    ++session.WorldScene().mapEffects.scene.valueC8A742;
                }
            }
        }

        MapEffectRecord* record = session.WorldScene().mapEffects.active;
        while (record != nullptr) {
            if (record->kind == 1) {
                const std::int32_t velocityX = record->value08;
                const std::int32_t oldX = record->x;
                const std::int32_t velocityY = record->value0C;
                const std::int32_t oldY = record->y;
                record->x = oldX + velocityX;
                record->y = oldY + velocityY;
                ApplyMapEffectDirection(session, *record);
                const std::int32_t finalX = record->x;
                if (finalX >= 640
                    || record->y >= 480) {
                    MapEffectRecord* const next = record->next;
                    ReleaseMapEffectRecord_46E390(session, record);
                    --session.WorldScene().mapEffects.scene.valueC8A742;
                    record = next;
                    continue;
                }
            }
            record = record->next;
            session.WorldScene().mapEffects.scene.valueC8A73C = 1;
        }
    } while (--cycles != 0);
    return cycles;
}

// 原函数：0x0046E4C0。
std::int32_t __cdecl AdvanceMapParticleCycles_46E4C0(
    session::ClientSession& session, const std::int32_t cycles)
{
    static_cast<void>(AdvanceMapStreakParticlesCycles_46EBB0(session, cycles));
    return AdvanceMapClusterParticlesCycles_46E940(session, cycles);
}

// 原函数：0x0046ED50。
void UpdateMapFlutterParticles_46ED50(session::ClientSession& session)
{
    const std::uint8_t started = session.WorldScene().mapEffects.startedC8A728;
    if ((started & 1u) == 0) {
        session.WorldScene().mapEffects.startedC8A728 = static_cast<std::uint8_t>(started | 1u);
        session.WorldScene().mapEffects.tickC8A730 = platform::ReadTickCount64();
    }

    const std::uint32_t selected = session.WorldScene().sceneType == 10
        ? session.WorldScene().mapEffects.scene.valueC8A76C
        : session.WorldScene().mapEffects.scene.valueC8A74E;
    const std::int16_t selectedLow =
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(selected));
    if (selectedLow != 0) {
        if (selectedLow >= 3) {
            const std::int32_t attempts = std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(2u * selected - 4u));
            for (std::int32_t index = 0; index < attempts; ++index) {
                CreateMapEffectKind4(session);
            }
        } else {
            const std::uint64_t now = platform::ReadTickCount64();
            const std::int16_t interval = std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(51u - 25u * selected));
            const std::uint64_t deadline = session.WorldScene().mapEffects.tickC8A730
                + static_cast<std::uint64_t>(static_cast<std::int64_t>(interval));
            if (deadline < now) {
                CreateMapEffectKind4(session);
            }
        }
    }

    MapEffectRecord* record = session.WorldScene().mapEffects.active;
    while (record != nullptr) {
        if (record->kind == 4) {
            const std::int32_t randomX = platform::Rand16() % 3;
            const std::int32_t oldX = record->x;
            const std::int32_t velocityX = record->value08;
            record->x = oldX + velocityX + (randomX - 1);

            const std::int32_t randomY = platform::Rand16() % 3;
            const std::int32_t velocityY = record->value0C;
            const std::int32_t oldY = record->y;
            const std::uint32_t remaining = record->remaining;
            record->y = oldY + velocityY + (randomY - 1);
            if (std::bit_cast<std::int32_t>(remaining) <= 0) {
                record->phase = static_cast<std::uint16_t>(platform::Rand16() % 3);
                record->value28 = platform::Rand16() % 8 + 1;
                const std::uint32_t nextVelocityY =
                    static_cast<std::uint32_t>(platform::Rand16() % 8 + 1);
                record->remaining = 4;
                record->value2C = static_cast<std::int32_t>(nextVelocityY);
            } else {
                record->remaining = remaining - 1u;
            }
            ApplyMapEffectDirection(session, *record);
            if (record->y >= 480) {
                MapEffectRecord* const next = record->next;
                ReleaseMapEffectRecord_46E390(session, record);
                --session.WorldScene().mapEffects.scene.valueC8A750;
                record = next;
                continue;
            }
        }
        record = record->next;
        session.WorldScene().mapEffects.scene.valueC8A73C = 1;
    }
}

// 原函数：0x0046E4A0。
void UpdateMapEffects_46E4A0(session::ClientSession& session)
{
    UpdateMapStreakParticles_46E4E0(session);
    UpdateMapClusterParticles_46E6C0(session);
    // 原 46E4AA/46E4AF 两次调用的 509080 仅有 retn。
    UpdateMapFlutterParticles_46ED50(session);
    UpdateDirectionalMapEffects_46F1D0(session);
}

// 原函数：0x0046E0D0。
void __cdecl ConfigureDirectionalMapEffects_46E0D0(session::ClientSession& session, const std::int32_t mask, const std::int32_t value)
{
    if (mask == 0) {
        cg::yobi::YobiAction* const action = session.WorldScene().mapEffects.scene.actionC8A764;
        session.WorldScene().mapEffects.scene.valueC8A752 = 0;
        session.WorldScene().mapEffects.scene.valueC8A754 = 0;
        session.WorldScene().mapEffects.scene.value55DEA2 = -1;
        ClearMapEffectAction(action);
        return;
    }

    if ((mask & 8) != 0) {
        session.WorldScene().mapEffects.scene.valueC8A752 =
            static_cast<std::uint16_t>(value % 10);
        session.WorldScene().mapEffects.scene.value55DEA0 =
            static_cast<std::int16_t>((value % 10000) / 10);
        session.WorldScene().mapEffects.scene.value55DE9C =
            static_cast<float>(value / 10000);
    }
    if ((mask & 0x10) != 0) {
        session.WorldScene().mapEffects.scene.valueC8A754 =
            static_cast<std::uint16_t>(value % 10);
        session.WorldScene().mapEffects.scene.value55DEA0 =
            static_cast<std::int16_t>((value % 10000) / 10);
        session.WorldScene().mapEffects.scene.value55DE9C =
            static_cast<float>(value / 10000);
    }
    if ((mask & 0x20) == 0) {
        return;
    }
    ClearMapEffectAction(session.WorldScene().mapEffects.scene.actionC8A764);
    if (value == -1) {
        session.WorldScene().mapEffects.scene.value55DEA2 = -1;
        return;
    }
    session.WorldScene().mapEffects.scene.value55DEA2 = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(60 * (value / 100000)));
    session.WorldScene().mapEffects.scene.valueC8A762 =
        static_cast<std::int16_t>((value / 10000 % 10) % 8);
    session.WorldScene().mapEffects.scene.valueC8A760 =
        static_cast<std::int16_t>(value % 10000);
}

// 原函数：0x0046F160。
void ClearDirectionalMapEffects_46F160(session::ClientSession& session)
{
    MapEffectRecord* record = session.WorldScene().mapEffects.active;
    while (record != nullptr) {
        const std::uint16_t kind = record->kind;
        if (kind != 6 && kind != 7 && kind != 8) {
            record = record->next;
            continue;
        }
        if (kind == 8) {
            cg::yobi::MarkDeath(session.WorldScene().mapEffects.scene.actionC8A764);
            session.WorldScene().mapEffects.scene.actionC8A764 = nullptr;
        }
        MapEffectRecord* const next = record->next;
        ReleaseMapEffectRecord_46E390(session, record);
        --session.WorldScene().mapEffects.scene.valueC8A756;
        record = next;
    }
}

// 原函数：0x0046F090。
MapEffectRecord* CreateDirectionalMapEffect_46F090(
    session::ClientSession& session,
    const std::int16_t kind, const std::int32_t horizontalSign,
    const std::int32_t verticalSign, const std::int32_t phase,
    const std::int32_t speed, const std::int32_t graphicIndex)
{
    MapEffectRecord* const record = AcquireMapEffectRecord_46E340(session);
    if (record == nullptr) {
        return record;
    }

    record->kind = static_cast<std::uint16_t>(kind);
    const std::int32_t offset = verticalSign != 0
        ? phase % (horizontalSign != 0 ? 1920 : 1040)
        : phase % 880 + 1040;

    std::int32_t x = -400;
    std::int32_t y = -400;
    record->x = x;
    record->y = y;
    if (offset >= 1040) {
        y = offset - 1440;
        record->y = y;
    } else {
        x = offset - 400;
        record->x = x;
    }
    if (horizontalSign < 0) {
        x = 240 - record->x;
        record->x = x;
    }
    if (verticalSign < 0) {
        y = 80 - record->y;
        record->y = y;
    }
    const std::int32_t currentX = record->x;
    const std::int32_t currentY = record->y;
    const std::int32_t fixedX = currentX * 65536;
    const std::int32_t fixedY = currentY * 65536;
    record->value08 = fixedX;
    record->value0C = fixedY;
    record->speed = speed;
    record->graphicIndex = graphicIndex;
    ++session.WorldScene().mapEffects.scene.valueC8A756;
    return record;
}

// 原函数：0x0046F000。
std::int32_t __cdecl ApplyMapCameraDeltaToEffectOffset_46F000(session::ClientSession& session, std::int32_t* const x, std::int32_t* const y)
{
    float projectedX;
    float projectedY;
    ProjectWorldToScreen_46CE30(session, 0.0F, 0.0F, &projectedX, &projectedY);
    const std::int32_t currentX = std::bit_cast<std::int32_t>(
        static_cast<std::uint32_t>(static_cast<std::int64_t>(
            projectedX + 0.5)));
    const std::int32_t currentY = std::bit_cast<std::int32_t>(
        static_cast<std::uint32_t>(static_cast<std::int64_t>(
            projectedY + 0.5)));

    if (session.WorldScene().mapEffects.projectedX == -1) {
        session.WorldScene().mapEffects.projectedX = currentX;
        session.WorldScene().mapEffects.projectedY = currentY;
        return currentY;
    }

    const std::int32_t deltaX = currentX - session.WorldScene().mapEffects.projectedX;
    *x += deltaX;
    const std::int32_t deltaY = currentY - session.WorldScene().mapEffects.projectedY;
    *y += deltaY;
    session.WorldScene().mapEffects.projectedX = currentX;
    session.WorldScene().mapEffects.projectedY = currentY;
    return currentY;
}

// 原函数：0x0046F1D0。
void UpdateDirectionalMapEffects_46F1D0(session::ClientSession& session)
{
    if (session.WorldScene().sceneType == 10) {
        return;
    }

    double direction[2];
    platform::detail::Cg2dMapEffectDirection(
        session.WorldScene().mapEffects.scene.value55DEA0,
        &session.WorldScene().mapEffects.scene.value55DE9C,
        &session.WorldScene().mapEffects.scene.valueC8A758,
        &session.WorldScene().mapEffects.scene.valueC8A75C, direction);
    std::int32_t cameraX = 0;
    std::int32_t cameraY = 0;
    ApplyMapCameraDeltaToEffectOffset_46F000(session, &cameraX, &cameraY);
    platform::detail::MapEffectMotion motion;
    platform::detail::Cg2dMapEffectMotion(
        direction, cameraX, cameraY, &motion);

    if (session.WorldScene().mapEffects.scene.value55DEA2 == 0) {
        const std::int32_t phase = session.WorldScene().mapEffects.scene.valueC8A760;
        CreateDirectionalMapEffect_46F090(session, 8, motion.horizontalSign, motion.verticalSign,
            phase, 2000, phase % 3);
        session.WorldScene().mapEffects.scene.actionC8A764 =
            cg::yobi::NewYobiAction_404AE0(session, 3, 0);
        if (session.WorldScene().mapEffects.scene.actionC8A764 != nullptr) {
            cg::yobi::SetYobiActionField2A8(
                session.WorldScene().mapEffects.scene.actionC8A764, 110308);
            cg::yobi::SetYobiActionField2B0(
                session.WorldScene().mapEffects.scene.actionC8A764, 3);
            cg::yobi::SetYobiActionField2B8(
                session.WorldScene().mapEffects.scene.actionC8A764,
                session.WorldScene().mapEffects.scene.valueC8A762 % 8);
            cg::yobi::ClearYobiActionCallback(
                session.WorldScene().mapEffects.scene.actionC8A764);
            cg::yobi::SetYobiActionField15(
                session.WorldScene().mapEffects.scene.actionC8A764, 26);
        }
    }
    if (session.WorldScene().mapEffects.scene.value55DEA2 >= 0) {
        --session.WorldScene().mapEffects.scene.value55DEA2;
    }

    const auto spawn = [&motion, &session](
        const std::int16_t kind, const std::uint16_t level,
        const std::int32_t minimumSpeed) {
        if (level == 0) {
            return;
        }
        const float speed = session.WorldScene().mapEffects.scene.value55DE9C;
        if (!(speed > 0.0F || speed < 0.0F)) {
            return;
        }
        std::int32_t divisor = platform::detail::Cg2dMapEffectDivisor(
            static_cast<std::int32_t>(std::bit_cast<std::int16_t>(level)) - 1,
            &motion.magnitude);
        if (divisor == 0) {
            divisor = 1;
        }
        if (platform::Rand16() % divisor != 0) {
            return;
        }
        const std::int32_t graphicIndex = platform::Rand16() % 3;
        const std::int32_t recordSpeed =
            platform::Rand16() % 1000 + minimumSpeed;
        const std::int32_t phase = platform::Rand16();
        CreateDirectionalMapEffect_46F090(session, kind, motion.horizontalSign, motion.verticalSign,
            phase, recordSpeed, graphicIndex);
    };
    spawn(6, session.WorldScene().mapEffects.scene.valueC8A752, 1000);
    spawn(7, session.WorldScene().mapEffects.scene.valueC8A754, 500);

    MapEffectRecord* record = session.WorldScene().mapEffects.active;
    while (record != nullptr) {
        const std::uint16_t kind = record->kind;
        if (kind == 6 || kind == 7 || kind == 8) {
            std::int64_t delta[2];
            platform::detail::Cg2dMapEffectStep(
                record->speed,
                direction, delta);
            std::int32_t fixedX =
                record->value08
                + static_cast<std::int32_t>(delta[0]);
            record->value08 = fixedX;
            std::int32_t fixedY =
                record->value0C
                + static_cast<std::int32_t>(delta[1]);
            record->value0C = fixedY;
            fixedX += cameraX * 65536;
            record->value08 = fixedX;
            fixedY += cameraY * 65536;
            record->value0C = fixedY;
            const std::int32_t x = fixedX >> 16;
            const std::int32_t y = fixedY >> 16;
            record->x = x;
            record->y = y;
            if (x < -400 || x > 640 || y < -400 || y > 480) {
                if (record->kind == 8) {
                    cg::yobi::MarkDeath(session.WorldScene().mapEffects.scene.actionC8A764);
                    session.WorldScene().mapEffects.scene.actionC8A764 = nullptr;
                }
                MapEffectRecord* const next = record->next;
                ReleaseMapEffectRecord_46E390(session, record);
                --session.WorldScene().mapEffects.scene.valueC8A756;
                record = next;
                continue;
            }

            const std::uint16_t drawKind = record->kind;
            if (drawKind == 8 && session.WorldScene().mapEffects.scene.actionC8A764 != nullptr) {
                cg::yobi::SetYobiActionField30(
                    session.WorldScene().mapEffects.scene.actionC8A764, x + 150);
                const auto actionY = record->y;
                cg::yobi::SetYobiActionField34(
                    session.WorldScene().mapEffects.scene.actionC8A764, actionY + 150);
                cg::yobi::AdvanceYobiAnimationFrame_517880(
                    session.WorldScene().mapEffects.scene.actionC8A764, 100, 0, 0);
                cg::yobi::YobiAction* const action = session.WorldScene().mapEffects.scene.actionC8A764;
                const std::int32_t imageNo = cg::yobi::GetYobiActionField20(action);
                const std::int32_t drawY = cg::yobi::GetYobiActionField34(action);
                const std::int32_t drawX = cg::yobi::GetYobiActionField30(action);
                cg::render::DrawGraphic(drawX, drawY, 0, imageNo, 0, nullptr);
            }
            if (drawKind == 7) {
                const auto index = record->graphicIndex;
                render::DrawGraphic3_520970(
                    x, y, 1, 14648, 0, 1, 0,
                    session.WorldScene().mapEffects.drawModes.data() + 3 + index);
            } else if (drawKind == 6 || drawKind == 8) {
                const auto index = record->graphicIndex;
                const auto speed = record->speed;
                const auto drawX = record->x;
                const auto drawY = record->y;
                render::DrawGraphic3_520970(
                    drawX, drawY, static_cast<std::uint8_t>(speed / 200 + 15),
                    14648, 0, 1, 0, session.WorldScene().mapEffects.drawModes.data() + index);
            }
        }
        record = record->next;
        session.WorldScene().mapEffects.scene.valueC8A73C = 1;
    }
}

// 原函数：0x00440FF0。
std::int32_t DrawObservationTravelBackground_440FF0(session::ClientSession& session)
{
    const std::int32_t direction = cg::yobi::ReadMapObservationDirection(session);
    constexpr std::array<std::int32_t, 8> angles {315, 270, 225, 180, 135, 90, 45, 0};
    const auto angle = static_cast<std::int16_t>(angles[direction]);
    const render::GraphicDescriptor16 descriptor {
        -320, 340, 64, 48, 0xFFFFFFFFu, 1, cg::render::GraphicMixFlag_None, 0,
    };
    session.WorldScene().mapEffects.scene.valueC8A752 = 2;
    session.WorldScene().mapEffects.scene.valueC8A754 = 2;
    session.WorldScene().mapEffects.scene.value55DE9C = 6.0F;
    session.WorldScene().mapEffects.scene.value55DEA0 = angle;
    UpdateDirectionalMapEffects_46F1D0(session);

    std::int32_t result = 0;
    for (std::int32_t y = 0; y < 480; y += 48) {
        for (std::int32_t x = 0; x < 640; x += 64) {
            result = render::DrawGraphic3_520970(
                x, y, 0, 14648, 0, 1, 0, &descriptor);
        }
    }
    return result;
}

// 原六个入口共享473060发送尾；选项修改后重新读取，不按发送结果回滚。
static network::SendResult TogglePlayerOptionAndSend(session::ClientSession& session, const std::uint16_t mask)
{
    // 六个原入口先读低W8判位；写回仍操作同一options194低W16。
    const std::uint8_t options = *reinterpret_cast<const unsigned char*>(&session.WorldScene().player->options194);
    if ((options & mask) != 0) {
        session.WorldScene().player->options194 &= static_cast<std::uint16_t>(~mask);
    } else {
        session.WorldScene().player->options194 |= mask;
    }
    // 原473060取样后先读socket再保留低W16；原高W16被丢弃，不借新端下一字段冒充。
    const std::uint32_t sampledOptions = session.WorldScene().player->options194;
    const auto networkSession = session.Connection().CaptureSession();
    const std::int32_t value = static_cast<std::uint16_t>(sampledOptions);
    return session.Connection().SendPlayerOptions(value);
}

void MarkPlayerChatActive(session::ClientSession& session) noexcept
{
    auto* const flagBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18A);
    flagBytes[1] |= 0x20u;
}

} // namespace detail

namespace detail {

// 原函数：0x00504F10。
std::int32_t HasSkillRecipeForItem_504F10(session::ClientSession& session, const std::int32_t value, const std::int32_t mode)
{
    // 原额外F633A0读取别名为pairs[6]；按用户确认，仅搜索实际技能槽。
    for (const SkillRuntimeRecord& record : session.WorldScene().playerSkills.skills) {
        const std::int32_t skillId = record.skillId;
        const bool matches = mode == 1
            ? skillId >= 601 && skillId <= 605
            : (skillId >= 200 && skillId <= 214) || skillId == 2004 || skillId == 3103;
        if (!matches) {
            continue;
        }
        for (const SkillRecipeRecord& recipe : record.recipes8E8) {
            if (recipe.value10 == value) {
                return 1;
            }
        }
    }
    return 0;
}

// 原函数：0x00519950。
void ResetSkillRecipeSlots_519950(session::ClientSession& session, const std::int32_t index)
{
    SkillRuntimeRecord& record = session.WorldScene().playerSkills.skills[index];
    record.rebirthState4C48 = 0;
    for (SkillRecipeRecord& recipe : record.recipes8E8) {
        recipe.itemId = -1;
        for (SkillRecipeItem& item : recipe.items6C) {
            item.itemId = -1;
        }
    }
}

// 原函数：0x00518660。
std::int32_t CompareSkillDisplayEntries_518660(
    const SkillPairRecord* const left, const SkillPairRecord* const right)
{
    const bool leftUsed = left->used != 0;
    const bool rightUsed = right->used != 0;
    if (leftUsed != rightUsed) {
        return leftUsed ? -1 : 1;
    }
    if (!leftUsed) {
        return 0;
    }
    return (left->sequence > right->sequence) - (left->sequence < right->sequence);
}

// 原函数：0x00518600。
void BuildSortedSkillDisplayEntries_518600(
    const SkillRuntimeRecord* source, SkillPairRecord* const destination,
    const std::int32_t count)
{
    for (std::int32_t index = 0; index < count; ++index) {
        destination[index].used = source->name[0] != '\0' ? 1 : 0;
        destination[index].index = static_cast<std::uint16_t>(index);
        destination[index].sequence = source->sequence;
        ++source;
    }

    const auto sortCount = static_cast<std::uint32_t>(count);
    if (sortCount < 2) {
        return;
    }
    std::sort(destination, destination + sortCount,
        [](const SkillPairRecord& left, const SkillPairRecord& right) {
            return CompareSkillDisplayEntries_518660(&left, &right) < 0;
        });
}

 // 原全局：0x00FDA8A4。

// 两物品回复仅非空名称的字段尾相同，外层停止、清理及UI同步各自保留。
static void ApplyPlayerItemFields(
    session::ClientSession& session,
    const std::int32_t index, const std::int32_t nameField,
    const char* const payload, const char* const name,
    char* const memo, char* const description)
{
    PlayerItemRecord& record = session.WorldScene().playerItems[index];
    record.used = 1;
    if (std::strlen(name) <= 28) {
        record.name = cg::text::FromGbkWide(name);
    }
    const std::int32_t color =
        network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 1);
    record.color = color;
    if (color < 0) {
        record.color = 0;
    }
    network::ExtractDelimitedField_52CED0(payload, '|', nameField + 2, 767, description);
    input::UnescapeLegacyTextAndNotify_52D2F0(description);
    SetPlayerItemDescription_5196B0(session, index, description);
    record.hasDescription = !record.description[0].empty() ? 1 : 0;
    record.imageNo = network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 3);
    record.canUseInField = static_cast<std::uint16_t>(
        network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 4));
    record.battleUseFlag = static_cast<std::uint16_t>(
        network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 5));
    record.target = static_cast<std::uint16_t>(
        network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 6));
    record.level = network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 7);
    record.flags = static_cast<std::uint16_t>(
        network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 8));
    record.itemId = network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 9);
    record.itemType = network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 10);
    record.count = network::ParseDelimitedInteger_52CFA0(payload, '|', nameField + 11);
    network::ExtractDelimitedField_52CED0(payload, '|', nameField + 12, 255, memo);
    input::UnescapeLegacyTextAndNotify_52D2F0(memo);
    if (std::strlen(memo) <= 16) {
        record.memo = cg::text::FromGbkWide(memo);
    }
}

// 原函数：0x005196B0。
void SetPlayerItemDescription_5196B0(session::ClientSession& session, const std::int32_t index, const char* const text)
{
    PlayerItemRecord& record = session.WorldScene().playerItems[index];
    std::int32_t last = -1;
    for (std::int32_t line = 0; line < 32; ++line) {
        char row[96]; // 原每行最多32B；旧分行仍在GBK边界执行。
        if (input::ExtractLegacyLine_503AB0(row, 3072, text, line, 32, true) != 0) {
            record.description[line] = cg::text::FromGbkWide(row);
            last = line;
        } else {
            record.description[line].clear();
        }
    }
    while (last > 0 && record.description[last - 1].empty()) {
        --last;
    }
    if (last < 0) {
        record.pages = 0;
    } else {
        const std::int32_t pages = last / 8 + 1;
        record.pages = pages;
        if (pages > 4) {
            record.pages = 4;
        }
    }
}

// 原函数：0x0051B530。
void SwapPlayerInventorySlots_51B530(session::ClientSession& session, const std::int32_t first, const std::int32_t second)
{
    if (first < 0 || second < 0
        || static_cast<std::size_t>(first) >= session.WorldScene().playerItems.size()
        || static_cast<std::size_t>(second) >= session.WorldScene().playerItems.size()) {
        return;
    }
    PlayerItemRecord* const left = &session.WorldScene().playerItems[first];
    PlayerItemRecord* const right = &session.WorldScene().playerItems[second];
    const PlayerItemRecord temporary = *left;
    *left = *right;
    *right = temporary;
    if (first < 8) {
        left->flags |= 0x80u;
    }
    if (second < 8) {
        right->flags |= 0x80u;
    }
    ui::detail::WindowItemDrag_RemapHover(session, first, second);
}

} // namespace detail

namespace detail {

// 原函数：0x00519770。
void SetPetItemDescription_519770(
    session::ClientSession& session,
    const std::int32_t petIndex, const std::int32_t itemIndex, const char* const text)
{
    PlayerItemRecord& record = (*session.WorldScene().petRecords)[petIndex].items6E4[itemIndex];
    std::int32_t last = -1;
    for (std::int32_t line = 0; line < 32; ++line) {
        char row[96]; // 原每行最多32B；旧分行仍在GBK边界执行。
        if (input::ExtractLegacyLine_503AB0(row, 3072, text, line, 32, true) != 0) {
            record.description[line] = cg::text::FromGbkWide(row);
            last = line;
        } else {
            record.description[line].clear();
        }
    }
    while (last > 0 && record.description[last - 1].empty()) {
        --last;
    }
    record.pages = last < 0 ? 0 : last / 8 + 1;
}

// 原函数：0x0043C4E0。
void BeginBattleCommandSelection_43C4E0(session::ClientSession& session)
{
    session.WorldScene().battle.countdownActive = 1;
    const std::uint64_t tick = platform::ReadTickCount64();
    session.WorldScene().battle.commandDeadline = tick + session.Connection().GameplaySettings().battleCommandWaitMs;
    session.WorldScene().battle.countdownSecond = 0;
    session.WorldScene().battle.commandState = 0;
    session.WorldScene().battle.skillActionCount = 0;
    session.WorldScene().battle.petActionCount = 0;
    cg::yobi::DisableBattleActorIdleAnimation_43C040(session);
    cg::yobi::EnableCompletedBattleActorIdleAnimation_43BFF0(session);
    session.WorldScene().battle.commandX = platform::gWindowWidth - 147;
    session.WorldScene().battle.commandY = -106;
    session.WorldScene().battle.commandValue = 17;
    session.WorldScene().battle.skillUsed = 0;
    const std::int32_t pet = FindBattlePetIndex_43C4B0(session);
    if (session.WorldScene().battle.lastCommandPetIndex != pet) {
        session.WorldScene().battle.selectedPetTechniqueIndex = -1;
    }
}

// 原函数：0x00519920。
std::int32_t RefreshPetCount_519920(session::ClientSession& session)
{
    std::int32_t count = 0;
    session.WorldScene().petCount = 0;
    for (const PetRuntimeRecord& record : (*session.WorldScene().petRecords)) {
        if (record.used != 0) {
            ++count;
        }
    }
    session.WorldScene().petCount = count;
    return count;
}

// 原函数：0x00518580。
void BuildPetDisplayEntries_518580(
    const PetRuntimeRecord* source, PetPairRecord* destination, const std::int32_t count)
{
    for (std::int32_t index = 0; index < count; ++index) {
        destination->used = source->used;
        destination->index = static_cast<std::uint16_t>(index);
        destination->value = source->value6D0;
        ++source;
        ++destination;
    }
}

// 原函数：0x00492250。
void MarkPetDetailDraftChanged_492250(session::ClientSession& session)
{
    session.WorldScene().petDetailDraftChanged = 1;
}

} // namespace detail

namespace detail {

// 原 [0x5198A0,0x5198CB)：按原前向记录顺序复制，内部字符串使用值赋值。
void CopyTitleRecords_5198A0(
    TitleRecord* destination,
    const TitleRecord* source,
    const std::int32_t count)
{
    for (std::int32_t record = 0; record < count; ++record) {
        destination[record] = source[record];
    }
}

// MC01-C8：临时引用接std::qsort，避免搬动字符串；同键与双无效项仍等价。
// 原函数：0x005198D0。
void SortTitleRecords_5198D0(TitleRecord* const records, const std::uint32_t count)
{
    if (count < 2) {
        return;
    }
    const std::vector<TitleRecord> snapshot(records, records + count);
    std::vector<const TitleRecord*> ordered;
    ordered.reserve(count);
    for (const TitleRecord& record : snapshot) {
        ordered.push_back(&record);
    }
    std::qsort(ordered.data(), count, sizeof(const TitleRecord*),
        [](const void* left, const void* right) {
            return CompareTitleRecordsById_5198F0(
                *static_cast<const TitleRecord* const*>(left),
                *static_cast<const TitleRecord* const*>(right));
        });
    for (std::uint32_t index = 0; index < count; ++index) {
        records[index] = *ordered[index];
    }
}

// MC01-C8：非负id升序在前，负id组等价，同键返回0。
// 原函数：0x005198F0。
std::int32_t CompareTitleRecordsById_5198F0(const void* const left, const void* const right)
{
    const std::int32_t rightValue = static_cast<const TitleRecord*>(right)->id;
    const std::int32_t leftValue = static_cast<const TitleRecord*>(left)->id;
    const bool leftUsed = leftValue >= 0;
    const bool rightUsed = rightValue >= 0;
    if (leftUsed != rightUsed) {
        return leftUsed ? -1 : 1;
    }
    if (!leftUsed) {
        return 0;
    }
    return (leftValue > rightValue) - (leftValue < rightValue);
}

} // namespace detail

namespace detail {

// 原 46BD40 的四个独立 W32 计数槽；仅承载原位模式。
std::uint32_t gPrimaryMapGraphicCount_9FB934 = 0; // 原全局：0x009FB934。
std::uint32_t gMapObjectGraphicCount_9FB928 = 0; // 原全局：0x009FB928。
std::uint32_t gSpecialMapGraphicCount_9A86C0 = 0; // 原全局：0x009A86C0。
std::uint32_t gMapAttachmentDrawCount_9A7F78 = 0; // 原全局：0x009A7F78。

} // namespace detail

const std::array<std::int32_t, 5> gBattleValueThresholds54D93C {1, 4, 7, 10, 13}; // 原全局：0x0054D93C。

const std::array<std::int32_t, 22> gBattlePointIndices5536FC { // 原全局：0x005536FC。
    2, 1, 3, 0, 4, 7, 6, 8, 5, 9, 12, 11, 13, 10, 14, 17, 16, 18, 15, 19, 20, 21
};

namespace detail {

// 原 [0x468570,0x4687A3)：仅缺文件路径尝试建目录，旧头比较后可重写。
std::int32_t __cdecl EnsureMapCacheFile_468570(
    const std::int32_t a1, const std::int32_t a2,
    const std::int32_t a3, const std::int32_t a4,
    const std::int32_t a5, const std::int32_t a6,
    const std::int32_t a7)
{
    if (a3 == 0) {
        return 0;
    }

    const auto path = FormatMapDataPath_468520(a2, a1, a3);
    std::FILE* const file =
        _wfopen(path.c_str(), kMapReadMode);
    if (file == nullptr) {
        ::_wmkdir(kMapPathPrefix);
        auto directory = std::format(L"{}\\{}", kMapPathPrefix, a2);
        ::_wmkdir(directory.c_str());
        if (a2 > 0) {
            directory = std::format(L"{}\\{}\\{}", kMapPathPrefix, a2, a1);
            ::_wmkdir(directory.c_str());
        }
        return CreateEmptyMapCacheFile_4687B0(path.c_str(), a6, a7, a4, a5) >= 0 ? 1 : -1;
    }

    ::_fseeki64(file, 0, SEEK_SET);
    char label[4];
    label[0] = static_cast<char>(std::fgetc(file));
    label[1] = static_cast<char>(std::fgetc(file));
    label[2] = static_cast<char>(std::fgetc(file));
    label[3] = '\0';
    const std::uint8_t version = static_cast<std::uint8_t>(
        std::fgetc(file));
    std::int32_t oldSixth = 0;
    std::int32_t oldSeventh = 0;
    std::int32_t oldFourth = 0;
    std::int32_t oldFifth = 0;
    static_cast<std::uint32_t>(std::fread(&oldSixth, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&oldSeventh, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&oldFourth, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&oldFifth, 4, 1, file));
    std::fclose(file);

    if (a6 != oldSixth || a7 != oldSeventh
        || a4 != oldFourth || a5 != oldFifth
        || std::strcmp(label, "MAP") != 0
        || version != 1 || a2 == 2) {
        return CreateEmptyMapCacheFile_4687B0(path.c_str(), a6, a7, a4, a5) < 0 ? -1 : 0;
    }
    return 0;
}

// 原 [0x4687B0,0x4688A0)：四字段头后，三平面逐 WORD 写零。
std::int32_t __cdecl CreateEmptyMapCacheFile_4687B0(
    const wchar_t* const path,
    const std::int32_t first,
    const std::int32_t second,
    const std::int32_t height,
    const std::int32_t width)
{
    std::FILE* const file =
        _wfopen(path, L"wb");
    if (file == nullptr) {
        return -1;
    }
    std::fputc('M', file);
    std::fputc('A', file);
    std::fputc('P', file);
    std::fputc(1, file);
    static_cast<std::uint32_t>(std::fwrite(&first, 4, 1, file));
    static_cast<std::uint32_t>(std::fwrite(&second, 4, 1, file));
    static_cast<std::uint32_t>(std::fwrite(&height, 4, 1, file));
    static_cast<std::uint32_t>(std::fwrite(&width, 4, 1, file));
    const std::uint32_t zero = 0;
    for (std::int32_t plane = 0; plane < 3; ++plane) {
        for (std::int32_t row = 0; row < height; ++row) {
            for (std::int32_t column = 0; column < width; ++column) {
                static_cast<std::uint32_t>(std::fwrite(&zero, 2, 1, file));
            }
        }
    }
    std::fclose(file);
    return 0;
}

// 原 [0x4688A0,0x468BF5)：先写 tile/obj，hit 逐行更新共享缓冲后再写盘。
std::int32_t __cdecl WriteMapCacheRectangle_4688A0(session::ClientSession& session,
    const std::int32_t mapId, const std::int32_t floor,
    const std::int32_t xStart, const std::int32_t yStart,
    const std::int32_t xEnd, const std::int32_t yEnd,
    const std::uint16_t* const tile, const std::uint16_t* const obj,
    std::uint16_t* const hit)
{
    const auto path = FormatMapDataPath_468520(mapId, session.WorldScene().map.cachePathKey, floor);
    std::FILE* const file =
        _wfopen(path.c_str(), L"rb+");
    if (file == nullptr) {
        return -1;
    }

    for (int i = 0; i < 4; ++i) {
        std::fgetc(file);
    }
    std::int32_t ignoredFirst = 0;
    std::int32_t ignoredSecond = 0;
    std::int32_t fileWidth = 0;
    std::int32_t fileHeight = 0;
    static_cast<std::uint32_t>(std::fread(&ignoredFirst, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&ignoredSecond, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&fileWidth, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&fileHeight, 4, 1, file));

    const std::int32_t destinationWidth = xEnd - xStart;
    const std::int32_t sourceX = std::max(xStart, 0);
    const std::int32_t destinationX = std::max(-xStart, 0);
    const std::int32_t sourceY = std::max(yStart, 0);
    const std::int32_t destinationY = std::max(-yStart, 0);
    const std::int32_t copyWidth = std::min(xEnd, fileWidth) - sourceX;
    const std::int32_t copyHeight = std::min(yEnd, fileHeight) - sourceY;
    const std::int32_t sourceStart = sourceX + fileWidth * sourceY;
    const std::int32_t destinationStart =
        destinationX + destinationWidth * destinationY;
    const std::int32_t planeBytes = 2 * fileWidth * fileHeight;
    const std::uint32_t rowBytes =
        static_cast<std::uint32_t>(2 * copyWidth);

    if (copyHeight > 0) {
        const std::uint16_t* const planes[] {tile, obj};
        for (std::int32_t plane = 0; plane < 2; ++plane) {
            for (std::int32_t row = 0; row < copyHeight; ++row) {
                const std::int32_t fileRow =
                    20 + plane * planeBytes
                    + 2 * (sourceStart + row * fileWidth);
                ::_fseeki64(file, static_cast<std::int64_t>(static_cast<std::uint32_t>(fileRow)), SEEK_SET);
                static_cast<std::uint32_t>(std::fwrite(
                    planes[plane] + destinationStart + row * destinationWidth,
                    static_cast<std::uint32_t>(rowBytes), 1, file));
            }
        }

        for (std::int32_t row = 0; row < copyHeight; ++row) {
            std::uint16_t* const inputRow =
                hit + destinationStart + row * destinationWidth;
            const std::int32_t y = yStart + row;
            for (std::int32_t column = 0; column < copyWidth; ++column) {
                const std::uint16_t value =
                    static_cast<std::uint16_t>(inputRow[column] | 0xC000u);
                inputRow[column] = value;
                const std::int32_t x = xStart + column;
                if (session.WorldScene().map.floor == floor
                    && session.WorldScene().map.xStart <= x && x < session.WorldScene().map.xEnd
                    && session.WorldScene().map.yStart <= y && y < session.WorldScene().map.yEnd) {
                    static_cast<void>(SetMapCellHitValue_468C00(session, x, y, value));
                }
            }
            const std::int32_t fileRow =
                20 + 2 * planeBytes
                + 2 * (sourceStart + row * fileWidth);
            ::_fseeki64(file, static_cast<std::int64_t>(static_cast<std::uint32_t>(fileRow)), SEEK_SET);
            static_cast<std::uint32_t>(std::fwrite(inputRow, static_cast<std::uint32_t>(rowBytes), 1, file));
        }
    }
    std::fclose(file);
    return 0;
}

// 原 [0x469870,0x469C87)：四段定点 hit 探测，最多发布两项裁剪窗口。
std::int32_t FindMissingMapRectanglesAhead_469870(session::ClientSession& session, const std::int32_t direction)
{
    if (session.WorldScene().map.spanX < 51 || session.WorldScene().map.spanY < 51) {
        return 0;
    }
    if ((session.WorldScene().map.crypt->playerX > 11)) {
        static_cast<void>(
            (session.WorldScene().map.crypt->playerX - 11));
    }
    if ((session.WorldScene().map.crypt->playerY > 11)) {
        static_cast<void>(
            (session.WorldScene().map.crypt->playerY - 11));
    }
    if ((static_cast<std::int32_t>(std::bit_cast<std::int32_t>(session.WorldScene().map.width)) - session.WorldScene().map.crypt->playerX) > 11) {
        static_cast<void>(
            (session.WorldScene().map.crypt->playerX + 11));
    }
    if ((static_cast<std::int32_t>(std::bit_cast<std::int32_t>(session.WorldScene().map.height)) - session.WorldScene().map.crypt->playerY) > 11) {
        static_cast<void>(
            (session.WorldScene().map.crypt->playerY + 11));
    }

    session.WorldScene().map.missingRectangleCount = 0;
    std::int32_t found = 0;
    if (direction == 6 || direction == 7 || direction == 5) {
        const std::int32_t x =
            (session.WorldScene().map.crypt->playerX - 11);
        std::int32_t y =
            (session.WorldScene().map.crypt->playerY - 11);
        const std::int32_t span = session.WorldScene().map.spanX;
        for (std::int32_t step = 0; step < 23; ++step, ++y) {
            if (x >= 0 && x < std::bit_cast<std::int32_t>(session.WorldScene().map.width)
                && y >= 0 && y < std::bit_cast<std::int32_t>(session.WorldScene().map.height)
                && session.WorldScene().map.data.hits[static_cast<std::size_t>(
                    span * (step + 9) + 19)] == 0) {
                const std::size_t index = session.WorldScene().map.missingRectangleCount;
                session.WorldScene().map.windowEndX[index] = static_cast<std::int16_t>(x + 1);
                session.WorldScene().map.windowStartX[index] = static_cast<std::int16_t>(x - 1);
                session.WorldScene().map.windowStartY[index] = static_cast<std::int16_t>(y - 1);
                session.WorldScene().map.windowEndY[index] =
                    static_cast<std::int16_t>(y - step + 23);
                static_cast<void>(ClipMapRectangleToBounds_468290(session,
                    &session.WorldScene().map.windowStartX[index],
                    &session.WorldScene().map.windowStartY[index],
                    &session.WorldScene().map.windowEndX[index],
                    &session.WorldScene().map.windowEndY[index]));
                ++session.WorldScene().map.missingRectangleCount;
                found = 1;
                break;
            }
        }
    }

    if (direction == 0 || direction == 7 || direction == 1) {
        std::int32_t x =
            (session.WorldScene().map.crypt->playerX - 11);
        const std::int32_t y =
            (session.WorldScene().map.crypt->playerY - 11);
        const std::int32_t span = session.WorldScene().map.spanX;
        const std::int32_t xBound = std::bit_cast<std::int32_t>(session.WorldScene().map.width);
        for (std::int32_t step = 0; step < 23; ++step, ++x) {
            if (x >= 0 && x < xBound
                && y >= 0 && y < std::bit_cast<std::int32_t>(session.WorldScene().map.height)
                && session.WorldScene().map.data.hits[static_cast<std::size_t>(
                    9 * span + 19 + step)] == 0) {
                const std::size_t index = session.WorldScene().map.missingRectangleCount;
                session.WorldScene().map.windowStartY[index] = static_cast<std::int16_t>(y - 1);
                session.WorldScene().map.windowStartX[index] = static_cast<std::int16_t>(x - 1);
                session.WorldScene().map.windowEndX[index] =
                    static_cast<std::int16_t>(x - step + 23);
                session.WorldScene().map.windowEndY[index] = static_cast<std::int16_t>(y + 1);
                static_cast<void>(ClipMapRectangleToBounds_468290(session,
                    &session.WorldScene().map.windowStartX[index],
                    &session.WorldScene().map.windowStartY[index],
                    &session.WorldScene().map.windowEndX[index],
                    &session.WorldScene().map.windowEndY[index]));
                ++session.WorldScene().map.missingRectangleCount;
                found = 1;
                break;
            }
        }
    }
    if (std::bit_cast<std::int16_t>(session.WorldScene().map.missingRectangleCount) >= 2) {
        return found;
    }

    if (direction == 2 || direction == 1 || direction == 3) {
        const std::int32_t x =
            (session.WorldScene().map.crypt->playerX + 11);
        std::int32_t y =
            (session.WorldScene().map.crypt->playerY - 11);
        const std::int32_t span = session.WorldScene().map.spanX;
        const std::int32_t xBound = std::bit_cast<std::int32_t>(session.WorldScene().map.width);
        for (std::int32_t step = 0; step < 23; ++step, ++y) {
            if (x >= 0 && x < xBound
                && y >= 0 && y < std::bit_cast<std::int32_t>(session.WorldScene().map.height)
                && session.WorldScene().map.data.hits[static_cast<std::size_t>(
                    span * (step + 9) + 41)] == 0) {
                const std::size_t index = session.WorldScene().map.missingRectangleCount;
                session.WorldScene().map.windowStartY[index] = static_cast<std::int16_t>(y - 1);
                session.WorldScene().map.windowStartX[index] = static_cast<std::int16_t>(x);
                session.WorldScene().map.windowEndX[index] = static_cast<std::int16_t>(x + 2);
                session.WorldScene().map.windowEndY[index] =
                    static_cast<std::int16_t>(y - step + 23);
                static_cast<void>(ClipMapRectangleToBounds_468290(session,
                    &session.WorldScene().map.windowStartX[index],
                    &session.WorldScene().map.windowStartY[index],
                    &session.WorldScene().map.windowEndX[index],
                    &session.WorldScene().map.windowEndY[index]));
                ++session.WorldScene().map.missingRectangleCount;
                found = 1;
                break;
            }
        }
    }
    if (std::bit_cast<std::int16_t>(session.WorldScene().map.missingRectangleCount) >= 2) {
        return found;
    }

    if (direction == 4 || direction == 3 || direction == 5) {
        std::int32_t x =
            (session.WorldScene().map.crypt->playerX - 11);
        const std::int32_t y =
            (session.WorldScene().map.crypt->playerY + 11);
        const std::int32_t span = session.WorldScene().map.spanX;
        const std::int32_t xBound = std::bit_cast<std::int32_t>(session.WorldScene().map.width);
        for (std::int32_t step = 0; step < 23; ++step, ++x) {
            if (x >= 0 && x < xBound
                && y >= 0 && y < std::bit_cast<std::int32_t>(session.WorldScene().map.height)
                && session.WorldScene().map.data.hits[static_cast<std::size_t>(
                    31 * span + 19 + step)] == 0) {
                const std::size_t index = session.WorldScene().map.missingRectangleCount;
                session.WorldScene().map.windowStartY[index] = static_cast<std::int16_t>(y);
                session.WorldScene().map.windowStartX[index] = static_cast<std::int16_t>(x - 1);
                session.WorldScene().map.windowEndX[index] =
                    static_cast<std::int16_t>(x - step + 23);
                session.WorldScene().map.windowEndY[index] = static_cast<std::int16_t>(y + 2);
                static_cast<void>(ClipMapRectangleToBounds_468290(session,
                    &session.WorldScene().map.windowStartX[index],
                    &session.WorldScene().map.windowStartY[index],
                    &session.WorldScene().map.windowEndX[index],
                    &session.WorldScene().map.windowEndY[index]));
                ++session.WorldScene().map.missingRectangleCount;
                return 1;
            }
        }
    }
    return found;
}

// 原 [0x46AF30,0x46AFDE)：探测成功后逐项发送 UUN 并发布玩家快照。
std::uint32_t RequestMissingMapRectanglesAhead_46AF30(session::ClientSession& session)
{
    const std::int32_t direction =
        std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirections[0]);
    if (FindMissingMapRectanglesAhead_469870(session, direction) == 0) {
        return 0;
    }

    std::int32_t index = 0;
    while (index < std::bit_cast<std::int16_t>(session.WorldScene().map.missingRectangleCount)) {
        const std::size_t position = static_cast<std::size_t>(index);
        const std::int32_t endY = session.WorldScene().map.windowEndY[position];
        const std::int32_t endX = session.WorldScene().map.windowEndX[position];
        const std::int32_t startY = session.WorldScene().map.windowStartY[position];
        const std::int32_t startX = session.WorldScene().map.windowStartX[position];
        const std::int32_t floor = session.WorldScene().map.floor;
        const std::int32_t mapId = std::bit_cast<std::int32_t>(session.WorldScene().map.mapId);
        const auto networkSession = session.Connection().CaptureSession();
        static_cast<void>(session.Connection().RequestMapRectangle(mapId, floor, startX, startY, endX, endY));
        ++index;
    }

    session.WorldScene().map.waitingForRectangleData = 1;
    session.WorldScene().map.requestedRectangleDirection = static_cast<std::uint16_t>(direction);
    session.WorldScene().map.rectangleRequestPlayerX = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    session.WorldScene().map.rectangleRequestPlayerY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::uint64_t tick = platform::ReadTickCount64();
    session.WorldScene().mapRectangleRequestStartTick = tick;
    return static_cast<std::uint32_t>(tick);
}

// 原 [0x468C40,0x468F25)：成功打开才清三平面，逐行短读保留已清零后缀。
std::int32_t __cdecl ReadMapCacheRectangle_468C40(session::ClientSession& session,
    const std::int32_t mapId, const std::int32_t floor,
    const std::int32_t xStart, const std::int32_t yStart,
    const std::int32_t xEnd, const std::int32_t yEnd,
    std::uint16_t* const tile, std::uint16_t* const obj,
    std::uint16_t* const hit)
{
    const auto path = FormatMapDataPath_468520(mapId, session.WorldScene().map.cachePathKey, floor);
    std::FILE* const file =
        _wfopen(path.c_str(), kMapReadMode);
    if (file == nullptr) {
        ::PostQuitMessage(0);
        return -1;
    }

    std::memset(tile, 0, kMapBufferCells * sizeof(std::uint16_t));
    std::memset(obj, 0, kMapBufferCells * sizeof(std::uint16_t));
    std::memset(hit, 0, kMapBufferCells * sizeof(std::uint16_t));
    for (int i = 0; i < 4; ++i) {
        std::fgetc(file);
    }

    std::int32_t ignoredFirst = 0;
    std::int32_t ignoredSecond = 0;
    std::int32_t fileWidth = 0;
    std::int32_t fileHeight = 0;
    static_cast<std::uint32_t>(std::fread(&ignoredFirst, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&ignoredSecond, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&fileWidth, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&fileHeight, 4, 1, file));

    const std::int32_t destinationWidth = xEnd - xStart;
    const std::int32_t sourceX = std::max(xStart, 0);
    const std::int32_t destinationX = std::max(-xStart, 0);
    const std::int32_t sourceY = std::max(yStart, 0);
    const std::int32_t destinationY = std::max(-yStart, 0);
    const std::int32_t copyWidth = std::min(xEnd, fileWidth) - sourceX;
    const std::int32_t copyHeight = std::min(yEnd, fileHeight) - sourceY;
    const std::int32_t destinationStart =
        destinationX + destinationWidth * destinationY;
    if (copyHeight > 0) {
        std::uint16_t* const planes[] {tile, obj, hit};
        const std::int32_t planeBytes = 2 * fileWidth * fileHeight;
        for (std::int32_t plane = 0; plane < 3; ++plane) {
            for (std::int32_t row = 0; row < copyHeight; ++row) {
                const std::int32_t fileRow =
                    20 + plane * planeBytes
                    + 2 * ((sourceY + row) * fileWidth + sourceX);
                ::_fseeki64(file, static_cast<std::int64_t>(static_cast<std::uint32_t>(fileRow)), SEEK_SET);
                const std::int32_t destinationRow =
                    destinationStart + row * destinationWidth;
                static_cast<std::uint32_t>(std::fread(
                    planes[plane] + destinationRow,
                    static_cast<std::uint32_t>(2 * copyWidth), 1, file));
            }
        }
    }
    std::fclose(file);
    return 0;
}

} // namespace detail

namespace detail {

// R09：解码后的新图号沿BLM01同表别名取色，不另建newMapRes。
static std::uint8_t GetAutoMapColorIndex(const std::int32_t mapNo)
{
    if (mapNo >= 220000 && mapNo <= 265535) {
        return resource::gAutoMapColors927F48[mapNo - 200000];
    }
    if (mapNo <= 0 || mapNo >= static_cast<std::int32_t>(resource::AutoMapColorCapacity)) {
        return 0;
    }
    return resource::gAutoMapColors927F48[mapNo];
}

// 原函数：0x0046C840。
std::int32_t LoadAutoMapWindow_46C840(session::ClientSession& session,
    const std::int32_t floor, const std::int32_t playerX, const std::int32_t playerY)
{
    const std::int32_t mapId = std::bit_cast<std::int32_t>(session.WorldScene().map.mapId);
    std::memset(session.WorldScene().map.data.autoMapIndices, 0, sizeof(session.WorldScene().map.data.autoMapIndices));
    std::memset(session.WorldScene().map.data.autoMapColors, 0, sizeof(session.WorldScene().map.data.autoMapColors));
    const auto path = FormatMapDataPath_468520(mapId, session.WorldScene().map.cachePathKey, floor);
    std::FILE* const file =
        _wfopen(path.c_str(), kMapReadMode);
    if (file == nullptr) {
        return 0;
    }

    std::array<std::uint16_t, kAutoMapWindowCells> tile {};
    std::array<std::uint16_t, kAutoMapWindowCells> object {};
    std::array<std::uint16_t, kAutoMapWindowCells> hit {};
    ::_fseeki64(file, 12, SEEK_SET);
    // 原头读取不检查返回，未写字节不套用其他地图函数的补零特例。
    std::int32_t fileWidth;
    std::int32_t fileHeight;
    static_cast<std::uint32_t>(std::fread(&fileWidth, 4, 1, file));
    static_cast<std::uint32_t>(std::fread(&fileHeight, 4, 1, file));

    const std::int32_t sizeIndex = session.WorldScene().map.data.autoMapWindowIndex;
    const std::int32_t windowWidth = gAutoMapWindowSizes55DA94[sizeIndex].width;
    const std::int32_t windowHeight = gAutoMapWindowSizes55DA94[sizeIndex].height;
    const std::int32_t startX = playerX - windowWidth / 2;
    const std::int32_t startY = playerY - windowHeight / 2;
    const std::int32_t endX = startX + windowWidth;
    const std::int32_t endY = startY + windowHeight;
    std::int32_t sourceX = startX;
    std::int32_t sourceY = startY;
    std::int32_t copyWidth = windowWidth;
    std::int32_t copyHeight = windowHeight;
    std::int32_t destinationX = 0;
    std::int32_t destinationY = 0;
    if (startX < 0) {
        copyWidth += startX;
        sourceX = 0;
        destinationX = -startX;
    }
    if (endX > fileWidth) {
        copyWidth += fileWidth - endX;
    }
    if (startY < 0) {
        sourceY = 0;
        copyHeight += startY;
        destinationY = -startY;
    }
    if (endY > fileHeight) {
        copyHeight += fileHeight - endY;
    }
    const std::int32_t destinationStart = destinationX + windowWidth * destinationY;
    std::uint16_t* const planes[] {tile.data(), object.data(), hit.data()};
    std::int32_t planeOffset = 20;
    for (std::int32_t plane = 0; plane < 3; ++plane) {
        std::int32_t sourceCell = sourceX + fileWidth * sourceY;
        if (copyHeight > 0) {
            std::uint16_t* target = planes[plane] + destinationStart;
            for (std::int32_t row = 0; row < copyHeight; ++row) {
                ::_fseeki64(file,
                    static_cast<std::int64_t>(static_cast<std::uint32_t>(planeOffset + 2 * sourceCell)), SEEK_SET);
                static_cast<std::uint32_t>(std::fread(target,
                    static_cast<std::uint32_t>(2 * copyWidth), 1, file));
                sourceCell += fileWidth;
                target += windowWidth;
            }
        }
        if (plane < 2) {
            planeOffset += 2 * fileWidth * fileHeight;
        }
    }
    std::fclose(file);

    if (session.WorldScene().map.resourceMode == 1) {
        const std::int32_t index = session.WorldScene().map.data.autoMapWindowIndex;
        const std::int32_t height = gAutoMapWindowSizes55DA94[index].height;
        if (height > 0) {
            const std::int32_t width = gAutoMapWindowSizes55DA94[index].width;
            std::int32_t autRow = startX + fileWidth * startY;
            const std::uint16_t* flags = hit.data();
            std::uint32_t* output = session.WorldScene().map.data.autoMapColors;
            for (std::int32_t row = 0; row < height; ++row) {
                for (std::int32_t column = 0; column < width; ++column) {
                    if ((flags[column] & 0x4000u) != 0) {
                        const std::int32_t mapNo = ResolveMapGraphicNumber_46CF00(tile[row * width + column]);
                        const std::uint8_t colorIndex = mapNo >= 220000 && mapNo <= 265535
                            ? GetAutoMapColorIndex(mapNo) : 0;
                        const std::uint32_t paletteColor = render::GetAutoMapPaletteRgb(colorIndex);
                        if (paletteColor != 0) {
                            output[column] = paletteColor;
                        } else {
                            const AutRecordAF10D8& color = session.WorldScene().map.data.aut[autRow + column];
                            const std::uint32_t blue = color.value02;
                            const std::uint32_t green = color.value01;
                            const std::uint32_t red = color.value00;
                            output[column] = (red << 16) | (green << 8) | blue;
                        }
                    }
                }
                output += width;
                flags += width;
                autRow += fileWidth;
            }
        }
        return 1;
    }

    std::int16_t nextIndex = session.WorldScene().map.data.autoMapWindowIndex;
    std::int32_t currentIndex = nextIndex;
    const std::int32_t tileHeight = gAutoMapWindowSizes55DA94[currentIndex].height;
    if (tileHeight > 0) {
        const std::int32_t width = gAutoMapWindowSizes55DA94[currentIndex].width;
        std::int32_t cell = 0;
        for (std::int32_t row = 0; row < tileHeight; ++row) {
            for (std::int32_t column = 0; column < width; ++column) {
                if ((hit[cell + column] & 0x4000u) != 0) {
                    session.WorldScene().map.data.autoMapIndices[cell + column] =
                        GetAutoMapColorIndex(ResolveMapGraphicNumber_46CF00(tile[cell + column]));
                }
            }
            cell += width;
        }
        nextIndex = session.WorldScene().map.data.autoMapWindowIndex;
    }

    std::int32_t row = 0;
    std::int32_t height = gAutoMapWindowSizes55DA94[currentIndex].height;
    while (row < height) {
        std::int32_t width = gAutoMapWindowSizes55DA94[currentIndex].width;
        std::int32_t column = 0;
        while (column < width) {
            const std::int32_t cell = row * width + column;
            if ((hit[cell] & 0x4000u) != 0) {
                const std::int32_t mapNo = ResolveMapGraphicNumber_46CF00(object[cell]);
                const std::uint8_t color = GetAutoMapColorIndex(mapNo);
                if (color != 0) {
                    std::int32_t graphicIndex;
                    resource::GetGraphicMapNoIndex(mapNo, &graphicIndex);
                    std::uint16_t flag;
                    resource::GetGraphicFlag1(std::bit_cast<std::uint32_t>(graphicIndex), &flag);
                    if (flag != 0) {
                        const std::int32_t currentWidth =
                            gAutoMapWindowSizes55DA94[session.WorldScene().map.data.autoMapWindowIndex].width;
                        session.WorldScene().map.data.autoMapIndices[row * currentWidth + column] = color;
                    } else {
                        std::uint16_t sx;
                        std::uint16_t sy;
                        resource::GetGraphicSxSy(std::bit_cast<std::uint32_t>(graphicIndex), &sx, &sy);
                        const std::int32_t spanY = std::bit_cast<std::int16_t>(sy);
                        if (spanY > 0) {
                            const std::int32_t spanX = std::bit_cast<std::int16_t>(sx);
                            std::int32_t targetRow = row;
                            for (std::int32_t offsetY = 0; offsetY < spanY; ++offsetY) {
                                for (std::int32_t offsetX = 0; offsetX < spanX; ++offsetX) {
                                    if (targetRow >= 0) {
                                        const std::int32_t currentWidth =
                                            gAutoMapWindowSizes55DA94[session.WorldScene().map.data.autoMapWindowIndex].width;
                                        if (column + offsetX < currentWidth) {
                                            session.WorldScene().map.data.autoMapIndices[
                                                targetRow * currentWidth + column + offsetX] = color;
                                        }
                                    }
                                }
                                --targetRow;
                            }
                        }
                    }
                }
            }
            nextIndex = session.WorldScene().map.data.autoMapWindowIndex;
            ++column;
            width = gAutoMapWindowSizes55DA94[nextIndex].width;
        }
        currentIndex = nextIndex;
        ++row;
        height = gAutoMapWindowSizes55DA94[currentIndex].height;
    }
    return 1;
}

// 原 [0x46DC60,0x46DC85)；整块清零完成后才逐项写 +4 哨兵。
void __cdecl ResetCutMapData_46DC60(session::ClientSession& session)
{
    std::memset(&session.WorldScene().map.data.cut, 0, sizeof(session.WorldScene().map.data.cut));
    for (CutRecord9FB954& record : session.WorldScene().map.data.cut.records) {
        record.value04 = -1;
    }
}

// 原 [0x46DB00,0x46DC55)；保留短读后继续、失败消息及完整返回值。
std::int32_t __cdecl LoadCutMapData_46DB00(session::ClientSession& session, std::int32_t selected)
{
    ResetCutMapData_46DC60(session);
    const auto path = std::format(L"bin\\PUK2\\cutdat\\{}.cut", selected);
    std::FILE* const file =
        _wfopen(path.c_str(), kCutReadMode554920);
    if (file == nullptr) {
        platform::ShowWideMessage(L"cut地图档开启失败。" /* 原提示当前采用GBK窄字节；两个正文与各自标题按调用顺序配对。 */ /* 原常量参考：0x0055DE3C。 */, kCutCaption5536B8, 0x10);
        const std::int32_t response =
            platform::ShowWideMessage(kCutMessage55DE20, kCutCaption55DE30, 0x11);
        if (response != 1) {
            return response;
        }
        return ::PostMessageW(reinterpret_cast<HWND>(platform::gLegacyWindow), 0x10, 0, 0);
    }

    static_cast<std::uint32_t>(std::fread(&session.WorldScene().map.data.cut, 12, 1, file));
    const std::int32_t count0A = static_cast<std::int32_t>(session.WorldScene().map.data.cut.count0A);
    const std::int32_t count08 = static_cast<std::int32_t>(session.WorldScene().map.data.cut.count08);
    const std::int32_t count06 = static_cast<std::int32_t>(session.WorldScene().map.data.cut.count06);
    const std::int32_t count = count0A + count08 + count06;
    for (std::int32_t index = 0; index < count; ++index) {
        CutRecord9FB954& record = session.WorldScene().map.data.cut.records[index];
        static_cast<std::uint32_t>(std::fread(&record.value00, 4, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value04, 2, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value06, 2, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value08, 2, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value0A, 2, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value0C, 2, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value0E, 2, 1, file));
        static_cast<std::uint32_t>(std::fread(&record.value10, 2, 1, file));
    }
    return std::fclose(file);
}

// 原 [0x46DC90,0x46DD35)；失败保留表，成功单次读取并返回完整关闭结果。
std::int32_t __cdecl LoadAutoMapColorData_46DC90(session::ClientSession& session, std::int32_t selected)
{
    const auto path = std::format(L"bin\\PUK2\\cutdat\\{}.aut", selected);
    std::FILE* const file =
        _wfopen(path.c_str(), kCutReadMode554920);
    if (file == nullptr) {
        platform::ShowWideMessage(L"aut地图档开启失败。" /* 原常量参考：0x0055DE68。 */, kCutCaption5536B8, 0x10);
        const std::int32_t response =
            platform::ShowWideMessage(kCutMessage55DE20, kCutCaption55DE30, 0x11);
        if (response != 1) {
            return response;
        }
        return ::PostMessageW(reinterpret_cast<HWND>(platform::gLegacyWindow), 0x10, 0, 0);
    }

    static_cast<std::uint32_t>(std::fread(session.WorldScene().map.data.aut, 1, 477603, file));
    return std::fclose(file);
}

// 原 [0x468200,0x46828D)：四次独立读取玩家坐标，裁剪后发布两个跨度。
std::uint16_t __cdecl UpdatePlayerMapWindow_468200(session::ClientSession& session)
{
    session.WorldScene().map.xStart = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(
            (session.WorldScene().map.crypt->playerX + -30)));
    session.WorldScene().map.yStart = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(
            (session.WorldScene().map.crypt->playerY + -20)));
    session.WorldScene().map.xEnd = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(
            (session.WorldScene().map.crypt->playerX + 21)));
    session.WorldScene().map.yEnd = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(
            (session.WorldScene().map.crypt->playerY + 31)));

    ClipMapRectangleToBounds_468290(session, &session.WorldScene().map.xStart, &session.WorldScene().map.yStart, &session.WorldScene().map.xEnd, &session.WorldScene().map.yEnd);
    const std::uint16_t xEnd = static_cast<std::uint16_t>(session.WorldScene().map.xEnd);
    const std::uint16_t yEnd = static_cast<std::uint16_t>(session.WorldScene().map.yEnd);
    const std::uint16_t spanX =
        xEnd - static_cast<std::uint16_t>(session.WorldScene().map.xStart);
    const std::uint16_t spanY =
        yEnd - static_cast<std::uint16_t>(session.WorldScene().map.yStart);
    session.WorldScene().map.spanX = std::bit_cast<std::int16_t>(spanX);
    session.WorldScene().map.spanY = std::bit_cast<std::int16_t>(spanY);
    return spanX;
}

// 原 [0x46CEC0,0x46CED6)：Y 的读取先于 X 的带参读取。
std::int32_t __cdecl GetPlayerMapCoordinateSum_46CEC0(session::ClientSession& session)
{
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    return (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(y));
}

// 原 [0x46CEE0,0x46CEFB)：同一读序，结果写入独立的 AF10C0。
std::int32_t __cdecl StorePlayerMapCoordinateSum_46CEE0(session::ClientSession& session)
{
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t result =
        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(y));
    session.WorldScene().map.playerCoordinateSum = std::bit_cast<std::uint32_t>(result);
    return result;
}

// 原 [0x468330,0x468511)：保留六次临时构造/析构及快照与 F32 写入交错。
std::uint32_t __cdecl SetPlayerMapPosition_468330(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    static_cast<void>(GetPlayerMapCoordinateSum_46CEC0(session));

    session.WorldScene().map.crypt->playerX = static_cast<std::int32_t>(x);

    session.WorldScene().map.crypt->playerY = static_cast<std::int32_t>(y);

    static_cast<void>(StorePlayerMapCoordinateSum_46CEE0(session));
    const double currentX =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    session.WorldScene().map.worldXBits = std::bit_cast<std::uint32_t>(
        static_cast<float>(currentX * 64.0));
    const double currentY =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::uint8_t snapshotXCount = session.WorldScene().map.crypt->playerX.readCount;
    const std::uint32_t snapshotXEncoded = session.WorldScene().map.crypt->playerX.encoded;
    const double scaledY = currentY * 64.0;
    const std::uint32_t snapshotXMask = session.WorldScene().map.crypt->playerX.mask;
    session.WorldScene().map.crypt->playerSnapshotX.readCount = snapshotXCount;
    const std::uint8_t snapshotYCount = session.WorldScene().map.crypt->playerY.readCount;
    session.WorldScene().map.crypt->playerSnapshotX.encoded = snapshotXEncoded;
    const std::uint32_t snapshotYEncoded = session.WorldScene().map.crypt->playerY.encoded;
    session.WorldScene().map.crypt->playerSnapshotX.mask = snapshotXMask;
    const std::uint32_t snapshotYMask = session.WorldScene().map.crypt->playerY.mask;
    session.WorldScene().map.crypt->playerSnapshotY.readCount = snapshotYCount;
    session.WorldScene().map.worldYBits = std::bit_cast<std::uint32_t>(
        static_cast<float>(scaledY));
    session.WorldScene().map.crypt->playerSnapshotY.encoded = snapshotYEncoded;
    session.WorldScene().map.crypt->playerSnapshotY.mask = snapshotYMask;

    session.WorldScene().map.movementStepXBits = 0;
    session.WorldScene().map.movementStepYBits = 0;
    session.WorldScene().map.partyCatchUpRateBits = 0x3F800000u;

    session.WorldScene().map.crypt->lastDrawPlayerX = std::int32_t{-1};

    session.WorldScene().map.crypt->lastDrawPlayerY = std::int32_t{-1};

    session.WorldScene().map.crypt->valueC27FF8 = std::int32_t{-1};

    session.WorldScene().map.crypt->valueC27FE8 = std::int32_t{-1};

    const std::uint32_t xBits = session.WorldScene().map.worldXBits;
    const std::uint32_t finalYBits = session.WorldScene().map.worldYBits;
    session.WorldScene().map.projectionReferenceXBits = xBits;
    session.WorldScene().map.projectionReferenceYBits = finalYBits;
    return finalYBits;
}

// 原 [0x467F30,0x4681AB)：八次独立临时构造，末尾透传表的一过尾指针。
std::int32_t* InitializeWorldMapState_467F30(session::ClientSession& session)
{
    SetWorldMapMetadata_4682E0(session, 0, 0, 0, 0, 0, 0, 0, 0);
    static_cast<void>(SetPlayerMapPosition_468330(session, 0, 0));

    std::optional<platform::LegacyCryptInt> first;
    first.emplace(static_cast<std::int32_t>(0));
    const std::uint32_t firstMask = first->mask;
    const std::uint32_t firstEncoded = first->encoded;
    const std::uint8_t firstReadCount = first->readCount;
    session.WorldScene().map.crypt->lastDrawPlayerX.mask = firstMask;
    session.WorldScene().map.crypt->lastDrawPlayerX.encoded = firstEncoded;
    session.WorldScene().map.crypt->lastDrawPlayerX.readCount = firstReadCount;

    std::optional<platform::LegacyCryptInt> second;
    session.WorldScene().map.crypt->lastDrawPlayerY = std::int32_t{0};
    first.reset();

    second.emplace(static_cast<std::int32_t>(0));
    const std::uint32_t thirdMask = second->mask;
    const std::uint32_t thirdEncoded = second->encoded;
    const std::uint8_t thirdReadCount = second->readCount;
    session.WorldScene().map.crypt->valueC27FF8.mask = thirdMask;
    session.WorldScene().map.crypt->valueC27FF8.encoded = thirdEncoded;
    session.WorldScene().map.crypt->valueC27FF8.readCount = thirdReadCount;

    session.WorldScene().map.crypt->valueC27FE8 = std::int32_t{0};
    second.reset();

    session.WorldScene().worldEntryRepliesPendingMask = 3;
    static_cast<void>(UpdatePlayerMapWindow_468200(session));
    session.WorldScene().movement.pathCount = 0;
    session.WorldScene().movement.pendingDirectionCount = 0;
    session.WorldScene().movement.pathRebuildPending = 0;
    session.WorldScene().map.waitingForRectangleData = 0;
    session.WorldScene().movement.continuousMovementActive = 0;

    session.WorldScene().map.crypt->valueC821E8 = std::int32_t{0};

    session.WorldScene().map.crypt->value9E03C0 = std::int32_t{0};

    session.WorldScene().map.crypt->coordinateSyncPending = std::int32_t{0};

    // 原末次改用独立var_1C，保留第三临时对象。
    session.WorldScene().map.crypt->rippleGate = std::int32_t{0};

    session.WorldScene().movement.transitionRequestPending = 0;
    session.WorldScene().movement.directionalTransitionPending = 0;
    session.WorldScene().movement.inputBlocked = 0;
    session.WorldScene().movement.leftHoldDurationMs = 0;
    session.WorldScene().movement.leftPressTick = 0;
    session.WorldScene().mapTransitionObservationPrepared = 0;
    session.WorldScene().mapTransitionReplyPending = 0;
    session.WorldScene().mapTransitionAwaitingRectangle = 0;
    session.WorldScene().mapNameReceivedDuringTransition = 0;
    session.WorldScene().pendingMapTransitionSequence = 0xFFFFu;
    session.WorldScene().pendingDirectionalTransitionSequence = 0xFFFFu;
    session.WorldScene().movement.finalFacingDirection = 0xFFFFu;

    static_cast<void>(ResetMapProjectionState_468F30(session));
    session.WorldScene().movement.mapWindowReloadPending = 0;
    return InitializeMapGraphicNumberTable_46CF20();
}

// 原 [0x468290,0x4682D7)：四个 S16 原地裁剪，末参数指针透传。
std::int16_t* __cdecl ClipMapRectangleToBounds_468290(session::ClientSession& session,
    std::int16_t* xStart,
    std::int16_t* yStart,
    std::int16_t* xEnd,
    std::int16_t* yEnd)
{
    if (*xStart < 0) {
        *xStart = 0;
    }
    if (*yStart < 0) {
        *yStart = 0;
    }
    const std::uint32_t xBound = session.WorldScene().map.width;
    if (*xEnd > std::bit_cast<std::int32_t>(xBound)) {
        *xEnd = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(xBound));
    }
    const std::uint32_t yBound = session.WorldScene().map.height;
    if (*yEnd > std::bit_cast<std::int32_t>(yBound)) {
        *yEnd = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(yBound));
    }
    return yEnd;
}

// 原 [0x468C00,0x468C32)：独立重读窗口状态，写完整 WORD 并返回左边界。
std::int32_t __cdecl SetMapCellHitValue_468C00(session::ClientSession& session,
    const std::int32_t x, const std::int32_t y, const std::uint16_t value)
{
    const std::int32_t top = session.WorldScene().map.yStart;
    const std::int32_t span = session.WorldScene().map.spanX;
    const std::int32_t left = session.WorldScene().map.xStart;
    const std::int32_t index = x - left + span * (y - top);
    session.WorldScene().map.data.hits[static_cast<std::size_t>(index)] = value;
    return left;
}

// MHT01：原 [0x46AE60,0x46AE94)；Y/跨度取样后求 Y 差再取 X，原低 BYTE 比较返完整 0/1。
std::int32_t __cdecl IsDirectionalMapTransitionCell_46AE60(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    const std::int32_t top = session.WorldScene().map.yStart;
    const std::int32_t span = session.WorldScene().map.spanX;
    const std::int32_t localY = y - top;
    const std::int32_t left = session.WorldScene().map.xStart;
    const std::int32_t index = span * localY - left + x;
    return static_cast<std::uint8_t>(session.WorldScene().map.data.hits[static_cast<std::size_t>(index)]) == 2;
}

// 原 [0x469240,0x469284)：按字节读取，两张原表查值并保留低 W16 状态。
std::int32_t __cdecl CalculateMapDataCrc_469240(
    const std::uint8_t* const bytes, const std::int32_t length)
{
    std::uint16_t state = 0;
    for (std::int32_t i = 0; i < length; ++i) {
        std::uint16_t next = kMapBitReverse55DAAC[bytes[i]];
        next ^= kMapCrcTable55DBAC[state >> 8];
        next ^= static_cast<std::uint16_t>((state & 0xFFu) << 8);
        state = next;
    }
    return state;
}

// 原 [0x469290,0x4693E9)：装载失败仍校验局部平面并可能发送 UUN。
std::int32_t __cdecl CheckMapRectangleCrcAndRequest_469290(
    network::CgConnection& connection, const std::int32_t first, const std::int32_t floor,
    const std::int32_t xStart, const std::int32_t yStart,
    const std::int32_t xEnd, const std::int32_t yEnd,
    const std::int32_t expectedTile, const std::int32_t expectedObj,
    const std::int32_t expectedHit)
{
    std::array<std::uint16_t, kMapBufferCells + 1> tile {};
    std::array<std::uint16_t, kMapBufferCells + 1> obj {};
    std::array<std::uint16_t, kMapBufferCells + 1> hit {};
    const std::int32_t width = xEnd - xStart;
    const std::int32_t height = yEnd - yStart;
    static_cast<void>(ReadMapCacheRectangle_468C40(connection.Owner(),
        std::bit_cast<std::int32_t>(connection.Owner().WorldScene().map.mapId),
        floor, xStart, yStart, xEnd, yEnd,
        tile.data(), obj.data(), hit.data()));

    if (height > 0) {
        const std::uint16_t mask = connection.Owner().WorldScene().map.resourceMode == 1 ? 0x01FFu : 0x0FFFu;
        std::int32_t rowStart = 0;
        for (std::int32_t row = 0; row < height; ++row) {
            for (std::int32_t column = 0; column < width; ++column) {
                hit[static_cast<std::size_t>(rowStart + column)] &= mask;
            }
            rowStart += width;
        }
    }

    constexpr std::int32_t kCheckedBytes = 0x5B2;
    const std::int32_t tileCheck = CalculateMapDataCrc_469240(
        reinterpret_cast<const std::uint8_t*>(tile.data()), kCheckedBytes);
    const std::int32_t objCheck = CalculateMapDataCrc_469240(
        reinterpret_cast<const std::uint8_t*>(obj.data()), kCheckedBytes);
    const std::int32_t hitCheck = CalculateMapDataCrc_469240(
        reinterpret_cast<const std::uint8_t*>(hit.data()), kCheckedBytes);
    if (expectedTile == tileCheck && expectedObj == objCheck
        && expectedHit == hitCheck) {
        return 1;
    }
    static_cast<void>(connection.RequestMapRectangle(first, floor, xStart, yStart, xEnd, yEnd));
    return 0;
}

// 原 [0x4691D0,0x469239)：两个 -1 临时对象各自构造、复制、析构。
void __cdecl InvalidateMapDrawPosition_4691D0(session::ClientSession& session)
{
    // 原第一组先读齐两个 W32 和 BYTE 计数，再依原序发布。
    // 现由整数赋值统一载荷发布：一次RNG，保留目标token与reserved。
    session.WorldScene().map.crypt->lastDrawPlayerX = std::int32_t{-1};

    // 原第二组先读齐两个 W32 和 BYTE 计数，再依原序发布。
    // 现由整数赋值统一载荷发布：一次RNG，保留目标token与reserved。
    session.WorldScene().map.crypt->lastDrawPlayerY = std::int32_t{-1};
}

// 原函数：0x00455C60。
void ResetTimedMapNotice_455C60(session::ClientSession& session)
{
    session.WorldScene().mapNotice.startTick = 0;
}

// 原函数：0x00455FC0。
void SynchronizeTimedMapNoticeWindow_455FC0(session::ClientSession& session)
{
    const std::uint64_t value = session.WorldScene().mapNotice.startTick;
    session.WorldScene().mapNotice.inputAndDrawOverride = 0;
    if (value == 0) {
        cg::yobi::YobiAction* const action = session.WorldScene().mapNotice.opening;
        if (action != nullptr) {
            static_cast<void>(cg::yobi::MarkDeath(action));
            session.WorldScene().mapNotice.opening = nullptr;
        }
        return;
    }
    if (ui::detail::WindowRuntime_States(session)[cg::ui::WindowId_TimerNotice].window == nullptr
        && session.WorldScene().mapNotice.opening == nullptr) {
        session.WorldScene().mapNotice.opening = ui::WindowRuntime_CreateAnimation(
            session, 39, 0, 0, &session.WorldScene().mapNotice.opening);
        static_cast<void>(audio::PlaySe_52C450(session, 56, 320));
    }
}

// 原函数：0x004ED670。
std::int32_t ShouldPlayBattleResultSound_4ED670(session::ClientSession& session)
{
    std::int32_t result = 0;
    for (const BattleResultRecord& record : session.WorldScene().battleResult.records) {
        if (record.value02 == 1) {
            result = 1;
        }
    }
    for (const BattleSkillResultRecord& record : session.WorldScene().battleResult.skills) {
        if (record.value00 == 1) {
            result = 1;
        }
    }
    return result;
}

// 原函数：0x00504A50。
void OpenPendingBattleResultWindow_504A50(session::ClientSession& session)
{
    const std::int16_t mode = std::bit_cast<std::int16_t>(session.WorldScene().battleResult.pendingMode);
    if (mode <= 0) {
        return;
    }
    if (mode == 1) {
        static_cast<void>(ui::WindowRuntime_CreateAnimation(session, cg::ui::WindowId_BattleResult, 1, 0, nullptr));
        if (ShouldPlayBattleResultSound_4ED670(session) != 0) {
            static_cast<void>(audio::PlaySe_52C450(session, 64, 320));
        }
        session.WorldScene().battleResult.pendingMode = 0;
    } else if (mode == 2) {
        static_cast<void>(ui::WindowRuntime_CreateAnimation(session, cg::ui::WindowId_DpResult, 1, 0, nullptr));
        session.WorldScene().battleResult.pendingMode = 0;
    } else {
        session.WorldScene().battleResult.pendingMode = 0;
    }
}

// 原[51C7D0,51D447)完整22状态；共享尾保持原同帧跳转，见场景明细normal-scene-complete。
void DrawNormalScene_51C7D0(session::ClientSession& session)
{
    const bool submitPixels = cg::session::GetClientHost().CurrentSession() == &session;
    auto& inputs = session.UiFrame().native.inputs;
    auto& skillOperation = session.UiFrame().native.skillOperation;
    auto& worldScene = session.WorldScene();
    switch (session.WorldScene().sceneState) {
    case 0:
        session.WorldScene().sceneState = 100;
        worldScene.normalSceneInitialized = 0;
        worldScene.battle.entryPending = 0;
        [[fallthrough]];
    case 100:
        CreatePlayerMapPresence_519A80(session);
        ResetTimedMapNotice_455C60(session);
        RecreateMissingWorldObjectActions_446640(session);
        ResetCurrentDialogType_4D3170(session);
        ui::WindowRuntime_ProcessScene(session);
        cg::yobi::ResetObservationGroupList_43F220(session);
        static_cast<void>(UpdateUnreadMailPageHint_518DA0(session));
        input::SetContext_44B330(session, &inputs.chat);
        session.WorldScene().sceneState = 101;
        [[fallthrough]];
    case 101:
        if (session.WorldScene().worldEntryRepliesPendingMask != 0) {
            session.WorldScene().frameBackgroundMode = 0;
            return;
        }
        [[fallthrough]];
    case 102:
        worldScene.normalSceneWaitFrames = 0;
        session.WorldScene().sceneState = 104;
        return;
    case 104: {
        ApplyPendingMapPaletteReply_51D6F0(session);
        UpdateDayPeriodPaletteAndTimers_458F00(session);
        if (worldScene.normalSceneWaitFrames < 5) {
            goto waitFrame;
        }
        cg::render::gGraphicQueue.count = 0;
        cg::render::gTextQueue.count = 0;
        static_cast<void>(render::ResetGraphicCache_456D30());
        skillOperation.rebirthEnabled = 0;
        ResetMapDrawCacheCounts_46BD40();
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        RenderChara_521F20(session);
        audio::ResetBgmPlayback_52B940(session);
        DrawMapSceneWithMarkers_469020(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        input::ProcessKeyInput_4596D0(session);
        input::BrowseChatHistory_44A1B0(session);
        RenderInput_4590E0(session);
        render::SortTextures_520790();
        if (submitPixels) {
            static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        }
        render::gRenderQueueMode103CF10 = 0;
        render::DrawAllQueued_520DD0(session);
        if (submitPixels) {
            static_cast<void>(render::CopyBackToTemp());
        }
        cg::render::gGraphicQueue.count = 0;
        render::gRenderQueueMode103CF10 = 1;
        cg::render::gTextQueue.count = 0;
        static_cast<void>(render::ResetGraphicCache_456D30());
        if (worldScene.mapBgmChangePending != 0) {
            static_cast<void>(audio::SelectBgmTarget_52C9C0(session, std::bit_cast<std::int32_t>(worldScene.pendingMapBgmIndex)));
            static_cast<void>(login::detail::CaptureCharacterBgmTarget_520750(session, session.Connection().LoginRequests().selectedCharacterIndex));
            static_cast<void>(login::detail::SaveCurrentLoginRecord_520200(session));
            static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(session.Audio().bgmTarget)));
            worldScene.worldBgmResumeIndex = session.Audio().bgmTarget;
            worldScene.mapBgmChangePending = 0;
            session.Audio().bgmRequest = 1;
        } else {
            static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(session.Audio().bgmTarget)));
        }
        const std::uint64_t tick = platform::ReadTickCount64();
        session.WorldScene().frameBackgroundMode = 2;
        if (submitPixels) {
            platform::gLastRenderDt = static_cast<double>(tick);
        }
        BeginSceneTransition(session);
        static_cast<void>(ProcessSceneTransitionEffect_51FDE0(session, 15, 8, 0x40000000u, true));
        session.WorldScene().sceneState = 103;
        ApplyPendingMapPaletteReply_51D6F0(session);
        return;
    }
    case 103:
        session.WorldScene().frameBackgroundMode = 2;
        if (ProcessSceneTransitionEffect_51FDE0(session, 15, 8, 0x40000000u) == 1) {
            worldScene.normalSceneInitialized = 1;
            session.WorldScene().mapNotice.startTick = platform::ReadTickCount64();
            session.WorldScene().sceneState = 20;
        }
        return;
    case 200:
        BeginSceneTransition(session);
        static_cast<void>(CaptureSceneAndSelectEvenVariant_51D750(session));
        if (submitPixels) {
            platform::gLastRenderDt = static_cast<double>(platform::ReadTickCount64());
        }
        ui::WindowRuntime_ProcessScene(session);
        session.WorldScene().sceneState = 201;
        [[fallthrough]];
    case 201: {
        const std::uint32_t gate = session.WorldScene().logoutToTownPending;
        session.WorldScene().frameBackgroundMode = 2;
        const std::int32_t selector = gate == 1 ? 14 : 16;
        const std::int32_t steps = gate == 1 ? 8 : 32;
        if (ProcessSceneTransitionEffect_51FDE0(session, selector, steps, 0x40000000u) == 1) {
            session.WorldScene().sceneState = 202;
        }
        goto inputTail;
    }
    case 202:
        if (session.WorldScene().mapTransitionReplyPending != 0) {
            session.WorldScene().frameBackgroundMode = 0;
            static_cast<void>(ui::WindowRuntime_Render(session));
            RenderInput_4590E0(session);
            return;
        }
        session.WorldScene().mapTransitionReplyPending = 0;
        [[fallthrough]];
    case 203:
        worldScene.normalSceneWaitFrames = 0;
        session.WorldScene().sceneState = 205;
        return;
    case 205: {
        ApplyPendingMapPaletteReply_51D6F0(session);
        UpdateDayPeriodPaletteAndTimers_458F00(session);
        if (worldScene.normalSceneWaitFrames < 5) {
            goto waitFrame;
        }
        render::ClearSurfaceTransformCache_44D490(session);
        ApplyPendingMapPaletteReply_51D6F0(session);
        if (submitPixels) {
            static_cast<void>(render::UpdatePalette_450BB0());
        }
        cg::render::gGraphicQueue.count = 0;
        cg::render::gTextQueue.count = 0;
        static_cast<void>(render::ResetGraphicCache_456D30());
        ResetMapDrawCacheCounts_46BD40();
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        RenderChara_521F20(session);
        InvalidateMapDrawPosition_4691D0(session);
        DrawMapSceneWithMarkers_469020(session);
        cg::core::NullSub_509080();
        if ((session.WorldScene().mapEffects.scene.valueC8A73E == 0 && session.WorldScene().mapEffects.scene.valueC8A740 != 0)
            || (static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) == 0
                && static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744 >> 16) != 0)) {
            InitializeMapEffectPool_46E2A0(session);
        }
        session.WorldScene().mapEffects.scene.valueC8A75C = 0;
        session.WorldScene().mapEffects.scene.valueC8A758 = 0;
        input::ProcessKeyInput_4596D0(session);
        input::BrowseChatHistory_44A1B0(session);
        render::SortTextures_520790();
        if (submitPixels) {
            static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        }
        ClearDirectionalMapEffects_46F160(session);
        if ((session.WorldScene().mapEffects.scene.valueC8A73E != 0 && session.WorldScene().mapEffects.scene.valueC8A740 == 0)
            || (static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) != 0
                && static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744 >> 16) == 0)) {
            static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 80));
        }
        render::gRenderQueueMode103CF10 = 0;
        render::DrawAllQueued_520DD0(session);
        if (submitPixels) {
            static_cast<void>(render::CopyBackToTemp());
        }
        render::gRenderQueueMode103CF10 = 1;
        cg::render::gGraphicQueue.count = 0;
        cg::render::gTextQueue.count = 0;
        static_cast<void>(render::ResetGraphicCache_456D30());
        const std::uint64_t tick = platform::ReadTickCount64();
        BeginSceneTransition(session);
        session.WorldScene().sceneState = 204;
        if (submitPixels) {
            platform::gLastRenderDt = static_cast<double>(tick);
        }
        ApplyPendingMapPaletteReply_51D6F0(session);
        [[fallthrough]];
    }
    case 204: {
        const std::uint32_t gate = session.WorldScene().logoutToTownPending;
        session.WorldScene().frameBackgroundMode = 2;
        const std::int32_t selector = gate == 1 ? 15 : 17;
        const std::int32_t steps = gate == 1 ? 8 : 32;
        if (ProcessSceneTransitionEffect_51FDE0(session, selector, steps, 0x40000000u) == 1) {
            ui::WindowRuntime_ProcessScene(session);
            session.WorldScene().mapNotice.startTick = platform::ReadTickCount64();
            const std::uint32_t changeBgm = worldScene.mapBgmChangePending;
            session.WorldScene().sceneState = 20;
            session.WorldScene().logoutToTownPending = 0;
            if (changeBgm != 0) {
                static_cast<void>(audio::SelectBgmTarget_52C9C0(session, std::bit_cast<std::int32_t>(worldScene.pendingMapBgmIndex)));
                static_cast<void>(login::detail::CaptureCharacterBgmTarget_520750(session, session.Connection().LoginRequests().selectedCharacterIndex));
                static_cast<void>(login::detail::SaveCurrentLoginRecord_520200(session));
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(session.Audio().bgmTarget)));
                worldScene.worldBgmResumeIndex = session.Audio().bgmTarget;
                worldScene.mapBgmChangePending = 0;
                session.Audio().bgmRequest = 1;
            }
            static_cast<void>(ui::WindowRuntime_Render(session));
        }
        goto inputTail;
    }
    case 250: {
        ui::WindowRuntime_ProcessScene(session);
        ClearDirectionalMapEffects_46F160(session);
        if ((session.WorldScene().mapEffects.scene.valueC8A73E != 0 && session.WorldScene().mapEffects.scene.valueC8A740 == 0)
            || (static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) != 0
                && static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744 >> 16) == 0)) {
            static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 80));
        }
        render::gRenderQueueMode103CF10 = 0;
        render::DrawAllQueued_520DD0(session);
        cg::render::gGraphicQueue.count = 0;
        render::gRenderQueueMode103CF10 = 1;
        cg::render::gTextQueue.count = 0;
        static_cast<void>(render::ResetGraphicCache_456D30());
        const std::uint64_t tick = platform::ReadTickCount64();
        BeginSceneTransition(session);
        session.WorldScene().sceneState = 204;
        if (submitPixels) {
            platform::gLastRenderDt = static_cast<double>(tick);
        }
        ApplyPendingMapPaletteReply_51D6F0(session);
        const std::int32_t bgm = cg::yobi::BeginObservationTravelScene_440FE0(session);
        session.Audio().bgmTarget = bgm;
        static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(bgm)));
        worldScene.worldBgmResumeIndex = session.Audio().bgmTarget;
        session.WorldScene().sceneState = 251;
        [[fallthrough]];
    }
    case 251:
        session.WorldScene().frameBackgroundMode = 0;
        static_cast<void>(DrawObservationTravelBackground_440FF0(session));
        ApplyPendingMapPaletteReply_51D6F0(session);
        static_cast<void>(NextRotationValue_455C70(session));
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        RenderChara_521F20(session);
        cg::core::NullSub_509080();
        input::ProcessKeyInput_4596D0(session);
        input::BrowseChatHistory_44A1B0(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        UpdateDayPeriodPaletteAndTimers_458F00(session);
        return;
    case 252: {
        cg::core::NullSub_509080();
        session.WorldScene().observationTravelTransitionCount = 0;
        ui::WindowRuntime_ProcessScene(session);
        session.WorldScene().mapNotice.startTick = platform::ReadTickCount64();
        ClearDirectionalMapEffects_46F160(session);
        if ((session.WorldScene().mapEffects.scene.valueC8A73E != 0 && session.WorldScene().mapEffects.scene.valueC8A740 == 0)
            || (static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) != 0
                && static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744 >> 16) == 0)) {
            static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 80));
        }
        ApplyPendingMapPaletteReply_51D6F0(session);
        ResetMapDrawCacheCounts_46BD40();
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        RenderChara_521F20(session);
        InvalidateMapDrawPosition_4691D0(session);
        DrawMapSceneWithMarkers_469020(session);
        cg::core::NullSub_509080();
        static_cast<void>(ui::WindowRuntime_Render(session));
        render::gRenderQueueMode103CF10 = 0;
        render::DrawAllQueued_520DD0(session);
        render::gRenderQueueMode103CF10 = 1;
        const std::uint64_t tick = platform::ReadTickCount64();
        cg::render::gGraphicQueue.count = 0;
        cg::render::gTextQueue.count = 0;
        if (submitPixels) {
            platform::gLastRenderDt = static_cast<double>(tick);
        }
        static_cast<void>(render::ResetGraphicCache_456D30());
        ResetMapDrawCacheCounts_46BD40();
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        RenderChara_521F20(session);
        DrawMapSceneWithMarkers_469020(session);
        cg::core::NullSub_509080();
        static_cast<void>(ui::WindowRuntime_Render(session));
        const std::uint32_t changeBgm = worldScene.mapBgmChangePending;
        session.WorldScene().logoutToTownPending = 0;
        if (changeBgm != 0) {
            static_cast<void>(audio::SelectBgmTarget_52C9C0(session, std::bit_cast<std::int32_t>(worldScene.pendingMapBgmIndex)));
            static_cast<void>(login::detail::CaptureCharacterBgmTarget_520750(session, session.Connection().LoginRequests().selectedCharacterIndex));
            static_cast<void>(login::detail::SaveCurrentLoginRecord_520200(session));
            static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(session.Audio().bgmTarget)));
            worldScene.worldBgmResumeIndex = session.Audio().bgmTarget;
            worldScene.mapBgmChangePending = 0;
            session.Audio().bgmRequest = 1;
        }
        session.WorldScene().sceneState = 20;
        return;
    }
    case 1:
        worldScene.normalSceneWaitFrames = 0;
        session.WorldScene().sceneState = 11;
        return;
    case 11: {
        ApplyPendingMapPaletteReply_51D6F0(session);
        UpdateDayPeriodPaletteAndTimers_458F00(session);
        if (worldScene.normalSceneWaitFrames < 30) {
            goto waitFrame;
        }
        session.WorldScene().sceneState = 1;
        CreatePlayerMapPresence_519A80(session);
        ResetTimedMapNotice_455C60(session);
        RecreateMissingWorldObjectActions_446640(session);
        ResetCurrentDialogType_4D3170(session);
        ui::WindowRuntime_ProcessScene(session);
        cg::yobi::ResetObservationGroupList_43F220(session);
        static_cast<void>(UpdateUnreadMailPageHint_518DA0(session));
        if (worldScene.normalSceneInitialized == 1) {
            cg::render::gGraphicQueue.count = 0;
            cg::render::gTextQueue.count = 0;
            static_cast<void>(render::ResetGraphicCache_456D30());
            ResetMapDrawCacheCounts_46BD40();
            static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
            RenderChara_521F20(session);
            audio::ResetBgmPlayback_52B940(session);
            static_cast<void>(UpdatePlayerMapWindow_468200(session));
            InvalidateMapDrawPosition_4691D0(session);
            DrawMapSceneWithMarkers_469020(session);
            if (session.Audio().bgmRequest == 0) {
                if (worldScene.mapBgmChangePending != 0) {
                    static_cast<void>(audio::SelectBgmTarget_52C9C0(session, std::bit_cast<std::int32_t>(worldScene.pendingMapBgmIndex)));
                    static_cast<void>(login::detail::CaptureCharacterBgmTarget_520750(session, session.Connection().LoginRequests().selectedCharacterIndex));
                    static_cast<void>(login::detail::SaveCurrentLoginRecord_520200(session));
                    static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(session.Audio().bgmTarget)));
                    worldScene.worldBgmResumeIndex = session.Audio().bgmTarget;
                    worldScene.mapBgmChangePending = 0;
                    worldScene.pendingMapBgmIndex = 0xFFFFFFFFu;
                } else {
                    const std::int32_t bgm = worldScene.worldBgmResumeIndex;
                    session.Audio().bgmTarget = bgm;
                    static_cast<void>(cg::audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(bgm)));
                }
                session.Audio().bgmRequest = 1;
            }
            static_cast<void>(ui::WindowRuntime_Render(session));
            if ((session.WorldScene().mapEffects.scene.valueC8A73E == 0 && session.WorldScene().mapEffects.scene.valueC8A740 != 0)
                || (static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) == 0
                    && static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744 >> 16) != 0)) {
                InitializeMapEffectPool_46E2A0(session);
            }
            session.WorldScene().mapEffects.scene.valueC8A75C = 0;
            session.WorldScene().mapEffects.scene.valueC8A758 = 0;
            input::ProcessKeyInput_4596D0(session);
            input::BrowseChatHistory_44A1B0(session);
            RenderInput_4590E0(session);
            render::SortTextures_520790();
            if (submitPixels) {
                static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
            }
            ClearDirectionalMapEffects_46F160(session);
            if ((session.WorldScene().mapEffects.scene.valueC8A73E != 0 && session.WorldScene().mapEffects.scene.valueC8A740 == 0)
                || (static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) != 0
                    && static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744 >> 16) == 0)) {
                static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 80));
            }
            ApplyPendingMapPaletteReply_51D6F0(session);
            if (submitPixels) {
                static_cast<void>(render::UpdatePalette_450BB0());
            }
            UpdateDayPeriodPaletteAndTimers_458F00(session);
            render::gRenderQueueMode103CF10 = 0;
            render::DrawAllQueued_520DD0(session);
            if (submitPixels) {
                static_cast<void>(render::CopyBackToTemp());
            }
            render::gRenderQueueMode103CF10 = 1;
            cg::render::gGraphicQueue.count = 0;
            cg::render::gTextQueue.count = 0;
            static_cast<void>(render::ResetGraphicCache_456D30());
            const std::uint64_t tick = platform::ReadTickCount64();
            const std::uint32_t gate = session.WorldScene().logoutToTownPending;
            if (submitPixels) {
                platform::gLastRenderDt = static_cast<double>(tick);
            }
            const std::int32_t selector = gate == 1 ? 15 : 13;
            session.WorldScene().frameBackgroundMode = 2;
            static_cast<void>(ProcessSceneTransitionEffect_51FDE0(session, selector, 8, 0x40000000u, true));
        } else {
            const std::int32_t state = session.WorldScene().sceneState;
            worldScene.normalSceneInitialized = 1;
            session.WorldScene().sceneState = state + 1;
        }
        input::ProcessKeyInput_4596D0(session);
        render::DrawInputText_4568A0(session, &inputs.chat);
        RenderInput_4590E0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        ApplyPendingMapPaletteReply_51D6F0(session);
        ++session.WorldScene().sceneState;
        return;
    }
    case 2: {
        const std::int32_t selector = session.WorldScene().logoutToTownPending == 1 ? 15 : 13;
        if (ProcessSceneTransitionEffect_51FDE0(session, selector, 8, 0x40000000u) == 1) {
            session.WorldScene().sceneState = 20;
            session.WorldScene().mapTransitionReplyPending = 0;
            session.WorldScene().logoutToTownPending = 0;
        }
        input::ProcessKeyInput_4596D0(session);
        render::DrawInputText_4568A0(session, &inputs.chat);
        RenderInput_4590E0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        ApplyPendingMapPaletteReply_51D6F0(session);
        return;
    }
    case 20:
        session.WorldScene().frameBackgroundMode = 0;
        static_cast<void>(CaptureMapTilesForTransition_51D640(session));
        session.WorldScene().sceneState = 3;
        [[fallthrough]];
    case 3: {
        session.WorldScene().frameBackgroundMode = 0;
        session.WorldScene().map.surfaceCacheEnabled = 0;
        ApplyPendingMapPaletteReply_51D6F0(session);
        ResetMapActorDrawKeys_4468F0(session);
        static_cast<void>(UpdateMapMouseTargetAndButtons_46F680(session));
        OpenPendingBattleResultWindow_504A50(session);
        static_cast<void>(NextRotationValue_455C70(session));
        static_cast<void>(UpdateWorldMapInputAndMovement_469C90(session));
        ResetMapDrawCacheCounts_46BD40();
        SynchronizeTimedMapNoticeWindow_455FC0(session);
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        RenderChara_521F20(session);
        UpdateMapEffects_46E4A0(session);
        DrawMapSceneWithMarkers_469020(session);
        cg::core::NullSub_509080();
        input::ProcessKeyInput_4596D0(session);
        input::BrowseChatHistory_44A1B0(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        UpdateDayPeriodPaletteAndTimers_458F00(session);
        if (worldScene.battle.entryPending != 1) {
            return;
        }
        static_cast<void>(DestroyPlayerMapPresence_519D50(session));
        ClearWorldObjectsAndActions_4464D0(session);
        static_cast<void>(RestorePlayerMovementSnapshot_4681B0(session));
        DetachPartyMapActions_51B0F0(session);
        session.WorldScene().mapNotice.startTick = 0;
        SynchronizeTimedMapNoticeWindow_455FC0(session);
        ResetTimedMapNotice_455C60(session);
        const std::uint32_t mask = session.WorldScene().map.crypt->value9FB918.mask;
        const std::uint32_t encoded = session.WorldScene().map.crypt->value9FB918.encoded;
        const std::uint8_t readCount = session.WorldScene().map.crypt->value9FB918.readCount;
        session.WorldScene().map.crypt->valueC821E8.mask = mask;
        session.WorldScene().map.crypt->valueC821E8.encoded = encoded;
        session.WorldScene().map.crypt->valueC821E8.readCount = readCount;
        session.WorldScene().map.crypt->coordinateSyncPending = std::int32_t{0};
        session.WorldScene().map.crypt->rippleGate = std::int32_t{1};
        session.WorldScene().movement.directionalTransitionPending = 0;
        session.WorldScene().movement.continuousMovementActive = 0;
        BeginSceneTransition(session);
        ui::WindowRuntime_ProcessScene(session);
        static_cast<void>(cg::yobi::ClearObservationGroups_43F230(session));
        ResumePlayerAfterObservation_51BEF0(session);
        platform::RequestRender_457010(session);
        static_cast<void>(audio::PlaySe_52C450(session, 201, 320));
        worldScene.worldBgmResumeIndex = audio::ReadBgmRecordIndex58D4F8(session);
        audio::ResetBgmPlayback_52B940(session);
        ++session.WorldScene().sceneState;
        return;
    }
    case 4:
        static_cast<void>(CaptureSceneAndSelectEvenVariant_51D750(session));
        session.WorldScene().frameBackgroundMode = 2;
        ui::WindowRuntime_ProcessScene(session);
        static_cast<void>(cg::yobi::ClearObservationGroups_43F230(session));
        ++session.WorldScene().sceneState;
        goto inputTail;
    case 5:
        if (ProcessSceneTransitionEffect_51FDE0(session, 12, 8, 0x40000000u) == 1) {
            static_cast<void>(SetCurrentSceneType(session, 10));
        }
        goto inputTail;
    default:
        return;
    }

waitFrame:
    if (submitPixels) {
        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
    }
    ++worldScene.normalSceneWaitFrames;
    return;

// 原函数：0x004596D0。
inputTail:
    input::ProcessKeyInput_4596D0(session);
    render::DrawInputText_4568A0(session, &inputs.chat);
    RenderInput_4590E0(session);
    cg::input::DrawAndAdvanceInputCaret_44A410(session);
}

// 原 [0x51D750,0x51D781)：复制结果不影响后续随机调用和完整 W32 写入。
std::uint32_t CaptureSceneAndSelectEvenVariant_51D750(session::ClientSession& session)
{
    if (cg::session::GetClientHost().CurrentSession() == &session) {
        static_cast<void>(render::CopyBackToTemp());
    }
    const std::uint32_t bits = static_cast<std::uint32_t>(
        platform::RandomRange_46FAF0(0, 35));
    const std::uint8_t low = static_cast<std::uint8_t>(bits) & 0xFEu;
    const std::uint32_t result = (bits & 0xFFFFFF00u) | low;
    session.WorldScene().capturedTransitionVariant = result;
    return result;
}

// 原 [0x51D6F0,0x51D743)：只消费 -1 与非负回复，其他负值保持原状态。
// PTR01：原51D6F0完整20条；持有回复值，调色板调用后按原序发布模式/已消费状态，正确正文保持。
void __cdecl ApplyPendingMapPaletteReply_51D6F0(session::ClientSession& session)
{
    auto& pendingIndex = session.WorldScene().pendingMapPaletteIndex;
    const std::int32_t value = pendingIndex;
    if (value == -1) {
        static_cast<void>(render::SelectSessionPalette(session, session.WorldScene().map.currentDayPeriod, 0));
        session.WorldScene().map.dayPeriodPaletteEnabled = 1;
        pendingIndex = -2;
    } else if (value >= 0) {
        static_cast<void>(render::SelectSessionPalette(session, value, 0));
        session.WorldScene().map.dayPeriodPaletteEnabled = 0;
        pendingIndex = -2;
    }
}

// GTP01：原 [0x458F40,0x458FC2)；旧 tick/remaining 先齐取，持有 ADD 结果判断，保原归零/tick 发布。
void __cdecl UpdatePlayerCountdown_458F40(session::ClientSession& session)
{
    const std::int32_t scene = session.WorldScene().sceneType;
    if (scene == 9) {
        if (session.WorldScene().player->action == nullptr) {
            return;
        }
    } else if (scene != 10) {
        return;
    }
    const std::uint64_t tick = platform::ReadTickCount64();
    if (session.WorldScene().player->timerMode10 != 0) {
        const std::uint64_t previousTick = session.WorldScene().player->timerTick14;
        const std::int32_t remaining = session.WorldScene().player->timerRemaining0C;
        const std::int64_t delta =
            std::bit_cast<std::int64_t>(previousTick - tick);
        const std::int64_t updated = remaining + delta;
        session.WorldScene().player->timerRemaining0C = static_cast<std::int32_t>(updated);
        if (updated < 0) {
            session.WorldScene().player->timerRemaining0C = 0;
            session.WorldScene().player->timerMode10 = 0;
        }
    }
    session.WorldScene().player->timerTick14 = tick;
}

// GTP01：原 [0x458F00,0x458F3A)；持有时段/模式、原过渡 3600，末尾总推进倒计时。
void __cdecl UpdateDayPeriodPaletteAndTimers_458F00(session::ClientSession& session)
{
    const std::int32_t category = GetCate_458EC0(&session.WorldScene().gameTime.value);
    if (session.WorldScene().map.currentDayPeriod != category) {
        const std::int32_t mode = session.WorldScene().map.dayPeriodPaletteEnabled;
        session.WorldScene().map.currentDayPeriod = category;
        if (mode == 1) {
            static_cast<void>(render::SelectSessionPalette(session, category, 3600));
        }
    }
    UpdatePlayerCountdown_458F40(session);
}

// GTP01：原 [0x519EB0,0x519EBA)；只写玩家唯一 W32 对象号，完整 S32 原样返回。
std::int32_t __cdecl SetPlayerObjectIndex_519EB0(session::ClientSession& session, const std::int32_t value)
{
    session.WorldScene().player->objectIndex = std::bit_cast<std::uint32_t>(value);
    return value;
}

// 原函数：0x0043CBB0。
void DrawBattleScene_43CBB0(session::ClientSession& session)
{
    const bool submitPixels = cg::session::GetClientHost().CurrentSession() == &session;
    auto& uiFrame = session.UiFrame();
    auto& inputs = session.UiFrame().native.inputs;
    auto& battleScene = session.WorldScene().battle;
    tweaks::AdvanceBattleAnimation(session); // personal-tweaks
    std::int32_t state = session.WorldScene().sceneState;
    if (static_cast<std::uint32_t>(state) >= 2U
        && static_cast<std::uint32_t>(state) <= 6U
        && battleScene.backgroundImage != battleScene.backgroundSnapshot) {
        CaptureBattleBackgroundSnapshot_43CB10(session);
        state = session.WorldScene().sceneState;
    }
    // 原退出门禁逐项读W16，保持短路，不读取整个W32后截断。
    const auto readBattleEffectWord = [](const std::uint32_t& effect, const std::size_t offset) {
        std::uint16_t value;
        std::memcpy(&value, reinterpret_cast<const std::uint8_t*>(&effect) + offset, sizeof(value));
        return value;
    };
    const auto clearBattleEffects = [&session] {
        session.WorldScene().mapEffects.scene.valueC8A768 = 0;
        session.WorldScene().mapEffects.scene.valueC8A76C = 0;
    };
    switch (state) {
    case 0: {
        battleScene.entryPending = 0;
        battleScene.namedEffects.fill({});
        std::int32_t title = 0;
        while (title < static_cast<std::int32_t>(session.WorldScene().sortedPlayerTitles.size())
            && session.WorldScene().sortedPlayerTitles[title].value != 1101) {
            ++title;
        }
        const bool titleFound = title < static_cast<std::int32_t>(session.WorldScene().sortedPlayerTitles.size());
        battleScene.attributeEffectFlags = 0;
        if (titleFound) {
            battleScene.attributeEffectFlags = 5;
        }
        if (session.WorldScene().mapEffects.scene.valueC8A73E != 0
            || static_cast<std::uint16_t>(session.WorldScene().mapEffects.scene.valueC8A744) != 0) {
            static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 160));
        }
        cg::yobi::YobiClearUp_404D30(session);
        cg::yobi::InitializeBattleScene_4383F0(session);
        session.WorldScene().battle.entryNoticeAction = nullptr;
        battleScene.exitAction = nullptr;
        BeginSceneTransition(session);
        session.WorldScene().battle.commandAction = nullptr;
        session.WorldScene().battleResult.pendingMode = 3;
        input::SetContext_44B330(session, &inputs.chat);
        CaptureBattleBackgroundSnapshot_43CB10(session);
        session.WorldScene().frameBackgroundMode = 2;
        input::BrowseChatHistory_44A1B0(session);
        if (session.WorldScene().map.resourceMode == 1) {
            const std::int32_t image = battleScene.backgroundImage;
            const bool specialBackground = image >= 238607 && image <= 238618;
            switch (battleScene.battleType) {
            case 1:
            case 4:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, specialBackground ? 34 : 25));
                break;
            case 2:
            case 3:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, 16));
                break;
            case 5:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, specialBackground ? 35 : 26));
                break;
            case 6:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, 26));
                break;
            default:
                break;
            }
        } else {
            switch (battleScene.battleType) {
            case 1:
            case 4:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, 13));
                break;
            case 2:
            case 3:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, 16));
                break;
            case 5:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, 14));
                break;
            case 6:
                static_cast<void>(cg::audio::LoadAndPlayBGM(session, 15));
                break;
            default:
                break;
            }
        }
        const std::int32_t floor = session.WorldScene().map.floor;
        if (floor >= 1457 && floor <= 1480) {
            static_cast<void>(cg::audio::LoadAndPlayBGM(session, 16));
        }
        const std::uint64_t tick = platform::ReadTickCount64();
        session.WorldScene().frameBackgroundMode = 2;
        if (submitPixels) {
            platform::gLastRenderDt = static_cast<double>(tick);
        }
        static_cast<void>(ProcessSceneTransitionEffect_51FDE0(session, 13, 8, 0x40000000U, true));
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        cg::core::NullSub_509080();
        ++session.WorldScene().sceneState;
        break;
    }
    case 1:
        if (ProcessSceneTransitionEffect_51FDE0(session, 13, 8, 0x40000000U) == 1) {
            CaptureBattleBackgroundSnapshot_43CB10(session);
            session.WorldScene().frameBackgroundMode = 3;
            const std::uint64_t tick = platform::ReadTickCount64();
            session.WorldScene().frameBackgroundMode = 3;
            if (submitPixels) {
                platform::gLastRenderDt = static_cast<double>(tick);
            }
            input::ProcessKeyInput_4596D0(session);
            input::BrowseChatHistory_44A1B0(session);
            static_cast<void>(ui::WindowRuntime_Render(session));
            RenderInput_4590E0(session);
            cg::input::DrawAndAdvanceInputCaret_44A410(session);
            cg::core::NullSub_509080();
            ui::WindowRuntime_ProcessScene(session);
            ++session.WorldScene().sceneState;
        } else {
            static_cast<void>(ui::WindowRuntime_Render(session));
            RenderInput_4590E0(session);
            cg::core::NullSub_509080();
        }
        input::ProcessKeyInput_4596D0(session);
        render::DrawInputText_4568A0(session, &inputs.chat);
        RenderInput_4590E0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        break;
    case 2: {
        input::ProcessKeyInput_4596D0(session);
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::SortBattleActions_405C30(session));
        RenderChara_521F20(session);
        input::BrowseChatHistory_44A1B0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        static_cast<void>(NextRotationValue_455C70(session));
        if ((*reinterpret_cast<const unsigned char*>(&session.WorldScene().battle.playerFlags) & 0x40U) != 0) {
            uiFrame.hoverText = L"等待战斗开始。" /* 原常量参考：0x005541CC。 */;
        }
        const std::int32_t readIndex = battleScene.cReadIndex;
        if (readIndex != battleScene.cWriteIndex) {
            const char* const source = battleScene.cQueue.data() + readIndex * 0x1000;
            const std::uint32_t size = static_cast<std::uint32_t>(std::strlen(source)) + 1U;
            const std::uint32_t wordBytes = size & ~3U;
            std::memcpy(battleScene.cText.data(), source, wordBytes);
            const std::int32_t nextIndex = readIndex + 1;
            const bool consumedLastSlot = nextIndex >= 4;
            battleScene.cReadIndex = nextIndex;
            std::memcpy(battleScene.cText.data() + wordBytes, source + wordBytes, size & 3U);
            if (consumedLastSlot) {
                battleScene.cReadIndex = 0;
            }
            cg::yobi::ParseBattleC_438550(session);
            if ((*reinterpret_cast<const unsigned char*>(&battleScene.fieldFlags) & 0x20U) != 0) {
                session.WorldScene().sceneState = 7;
                break;
            }
            cg::yobi::OrientEnteringBattleSides_43C9A0(session);
            const std::int32_t position = std::bit_cast<std::int32_t>(session.WorldScene().battle.position);
            const bool changed = session.WorldScene().battle.currentPosition != position;
            session.WorldScene().battle.currentPosition = position;
            if (changed) {
                std::int32_t index = 0;
                battleScene.sceneIndex = 0;
                do {
                    if (session.WorldScene().battle.allEntries[index] != nullptr) {
                        cg::yobi::UpdateBattleAlbumFlag_4238F0(session.WorldScene().battle.allEntries[index]);
                        index = battleScene.sceneIndex;
                    }
                    battleScene.sceneIndex = ++index;
                } while (index < 20);
            }
            session.WorldScene().battle.snapshotPetIndex = FindBattlePetIndex_43C4B0(session);
            ui::detail::WindowBattleCommand_SyncActorVitals(session);
            if (session.WorldScene().battle.currentPosition >= 20 && ui::detail::WindowRuntime_States(session)[cg::ui::WindowId_Spectator].window == nullptr) {
                static_cast<void>(ui::WindowRuntime_CreateAnimation(session, cg::ui::WindowId_Spectator, 1, 0, nullptr));
                static_cast<void>(audio::PlaySe_52C450(session, 56, 320));
            }
            session.WorldScene().sceneState = 3;
        }
        if ((*reinterpret_cast<const unsigned char*>(&session.WorldScene().battle.playerFlags) & 0x40U) != 0) {
            uiFrame.hoverText = L"等待回合结束。" /* 原常量参考：0x005541BC。 */;
        }
        break;
    }
    case 3:
        ui::detail::WindowBattleStateNotice_Open(session);
        input::ProcessKeyInput_4596D0(session);
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::SortBattleActions_405C30(session));
        RenderChara_521F20(session);
        cg::yobi::DrawBattleActorNames_43CA80(session);
        input::BrowseChatHistory_44A1B0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        static_cast<void>(NextRotationValue_455C70(session));
        if (cg::yobi::ReturnBattleActorsToFormation_43C910(session) == 1) {
            if (session.WorldScene().battle.entryNoticeAction != nullptr) {
                static_cast<void>(cg::yobi::MarkDeath(session.WorldScene().battle.entryNoticeAction));
                const std::uint32_t flags = session.WorldScene().battle.playerFlags & ~3U;
                session.WorldScene().battle.entryNoticeAction = nullptr;
                session.WorldScene().battle.playerFlags = flags;
            }
            BeginBattleCommandSelection_43C4E0(session);
            session.WorldScene().sceneState = 4;
        }
        break;
    case 4:
        input::ProcessKeyInput_4596D0(session);
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::SortBattleActions_405C30(session));
        cg::yobi::DrawBattleActorNames_43CA80(session);
        input::BrowseChatHistory_44A1B0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        static_cast<void>(NextRotationValue_455C70(session));
        ui::detail::WindowBattleCommand_Dispatch(session);
        RenderChara_521F20(session);
        UpdatePlayerCountdown_458F40(session);
        break;
    case 5: {
        input::ProcessKeyInput_4596D0(session);
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::SortBattleActions_405C30(session));
        RenderChara_521F20(session);
        cg::yobi::DrawBattleActorNames_43CA80(session);
        input::BrowseChatHistory_44A1B0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        static_cast<void>(NextRotationValue_455C70(session));
        UpdatePlayerCountdown_458F40(session);
        const std::int32_t readIndex = battleScene.mReadIndex;
        if (readIndex != battleScene.mWriteIndex) {
            const char* const source = battleScene.mQueue.data() + readIndex * 0x1000;
            const std::uint32_t size = static_cast<std::uint32_t>(std::strlen(source)) + 1U;
            const std::uint32_t wordBytes = size & ~3U;
            std::memcpy(battleScene.mText.data(), source, wordBytes);
            const std::int32_t nextIndex = readIndex + 1;
            const bool consumedLastSlot = nextIndex >= 4;
            battleScene.mReadIndex = nextIndex;
            std::memcpy(battleScene.mText.data() + wordBytes, source + wordBytes, size & 3U);
            if (consumedLastSlot) {
                battleScene.mReadIndex = 0;
            }
            battleScene.mScanOffset = 2;
            session.WorldScene().sceneState = 6;
        } else if (cg::yobi::Sub_43CA50(session) >= 2) {
            uiFrame.hoverText = L"等待其他玩家的输入指令。" /* 原常量参考：0x005541A0。 */;
        }
        break;
    }
    case 6:
        input::ProcessKeyInput_4596D0(session);
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::SortBattleActions_405C30(session));
        RenderChara_521F20(session);
        input::BrowseChatHistory_44A1B0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        RenderInput_4590E0(session);
        static_cast<void>(NextRotationValue_455C70(session));
        UpdatePlayerCountdown_458F40(session);
        break;
    case 7: {
        battleScene.activeEventMask = 0;
        battleScene.exitRequested = 1;
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::ConsumeBattleExitMessages_43BAA0(session));
        cg::yobi::ClearBattleAppendEffects_43BED0(session);
        battleScene.sceneIndex = 22;
        session.WorldScene().battle.allEntries.fill(nullptr);
        static_cast<void>(cg::audio::BeginBgmFadeOut_52B990(session));
        static_cast<void>(CaptureSceneAndSelectEvenVariant_51D750(session));
        const std::uint16_t firstEffect = readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A768, 0);
        const bool firstEffectPresent = firstEffect != 0;
        session.WorldScene().frameBackgroundMode = 2;
        if (firstEffectPresent
            || readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A768, 2) != 0
            || readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A76C, 0) != 0
            || readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A76C, 2) != 0) {
            clearBattleEffects();
            static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 160));
        }
        const std::int32_t currentState = session.WorldScene().sceneState;
        const std::int32_t nextState = currentState + 1;
        clearBattleEffects();
        BeginSceneTransition(session);
        session.WorldScene().sceneState = nextState;
        [[fallthrough]];
    }
    case 8: {
        input::ProcessKeyInput_4596D0(session);
        render::DrawInputText_4568A0(session, &inputs.chat);
        RenderInput_4590E0(session);
        cg::input::DrawAndAdvanceInputCaret_44A410(session);
        const std::int32_t selector = session.WorldScene().logoutToTownPending == 1 ? 14 : 12;
        if (ProcessSceneTransitionEffect_51FDE0(session, selector, 8, 0x40000000U) != 1) {
            break;
        }
        ui::WindowRuntime_ProcessScene(session);
        render::ClearSurfaceTransformCache_44D490(session);
        static_cast<void>(SetCurrentSceneTypeAndState(session, 9, 1));
        cg::yobi::YobiClearUp_404D30(session);
        DetachWorldObjectActions_446610(session);
        session.WorldScene().map.crypt->rippleGate = std::int32_t{0};
        static_cast<void>(session.Connection().AcknowledgeBattleExit(0));
        return;
    }
    case 9: {
        battleScene.exitRequested = 1;
        battleScene.activeEventMask = 0;
        static_cast<void>(cg::yobi::YobiUpdateAll_404C50(session));
        static_cast<void>(cg::yobi::ConsumeBattleExitMessages_43BAA0(session));
        battleScene.sceneIndex = 22;
        session.WorldScene().battle.allEntries.fill(nullptr);
        static_cast<void>(cg::audio::BeginBgmFadeOut_52B990(session));
        static_cast<void>(CaptureSceneAndSelectEvenVariant_51D750(session));
        const std::uint16_t firstEffect = readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A768, 0);
        const bool firstEffectPresent = firstEffect != 0;
        session.WorldScene().frameBackgroundMode = 2;
        if (firstEffectPresent
            || readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A768, 2) != 0
            || readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A76C, 0) != 0
            || readBattleEffectWord(session.WorldScene().mapEffects.scene.valueC8A76C, 2) != 0) {
            clearBattleEffects();
            static_cast<void>(AdvanceMapParticleCycles_46E4C0(session, 160));
        }
        clearBattleEffects();
        cg::yobi::YobiClearUp_404D30(session);
        DetachWorldObjectActions_446610(session);
        session.WorldScene().map.crypt->rippleGate = std::int32_t{0};
        session.WorldScene().map.crypt->sceneTransitionValue = std::int32_t{0};
        static_cast<void>(SetPendingSceneType(session, 7));
        return;
    }
    default:
        break;
    }

    if (session.WorldScene().frameBackgroundMode == 2) {
        return;
    }
    // G02：参考43D07B前置业务；保留Sub_4990A0内部的存活与可见门禁。
    if (session.Connection().GameplaySettings().showEnemyHpBars) {
        for (std::int32_t enemy = 10; enemy < 20; ++enemy) {
            cg::yobi::YobiAction* const actor = session.WorldScene().battle.entries[enemy];
            if (actor != nullptr && cg::yobi::ReadYobiBatchType(actor) == 0
                && (cg::yobi::GetYobiActionFlagsLowByte(actor) & 2u) == 0) {
                cg::yobi::DrawBattleActorHpBar_4990A0(session, enemy);
            }
        }
    }
    const std::int32_t position = session.WorldScene().battle.currentPosition;
    std::int32_t index = position < 10 || position >= 20 ? 0 : 10;
    const std::int32_t end = position < 10 ? 10 : 20;
    battleScene.sceneIndex = index;
    do {
        cg::yobi::YobiAction* const actor = session.WorldScene().battle.allEntries[index];
        if (actor != nullptr) {
            const auto& point = session.WorldScene().battle.graphicPoints[gBattlePointIndices5536FC[index]];
            bool atRest = cg::yobi::GetYobiActionField30(actor) == point[2]
                && cg::yobi::GetYobiActionField34(actor) == point[3];
            if (!atRest) {
                const std::int32_t action = cg::yobi::GetYobiActionField2B0(actor);
                atRest = action == 0 || action == 9 || action == 8 || action == 10 || action == 1;
            }
            if (atRest && cg::yobi::ReadYobiBatchType(actor) == 0 && (cg::yobi::GetYobiActionFlagsLowByte(actor) & 2U) == 0) {
                cg::yobi::DrawBattleActorHpBar_4990A0(session, index);
                index = battleScene.sceneIndex;
            }
        }
        battleScene.sceneIndex = ++index;
    } while (index < end);
    if (session.WorldScene().frameBackgroundMode == 2) {
        return;
    }
    UpdateMapEffects_46E4A0(session);
    if (battleScene.exitNotificationPending == 1) {
        session.WorldScene().sceneState = 7;
        battleScene.exitNotificationPending = 0;
    }
    cg::yobi::YobiAction* const exitAction = battleScene.exitAction;
    if (exitAction != nullptr && cg::yobi::ReadYobiActionHpOnce(exitAction) > 0) {
        cg::yobi::YobiAction* const action = battleScene.exitAction;
        const std::int32_t y = cg::yobi::GetYobiActionField34(action);
        const std::int32_t x = cg::yobi::GetYobiActionField30(action);
        if (cg::ui::HitTestMouseRect_5049A0(session, x + 20, y + 37, x + 110, y + 63, 213) == 1) {
            uiFrame.hoverText = L"结束观战。" /* 原常量参考：0x00554194。 */;
            const auto clicked = static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(session));
            const bool exitClicked = (clicked & 1U) != 0;
            static_cast<void>(0);
            if (exitClicked) {
                static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
                static_cast<void>(session.Connection().SendBattlePacket(L"U" /* 原常量参考：0x00554190。 */));
                session.WorldScene().sceneState = 7;
            }
        }
        cg::yobi::YobiAction* const drawAction = battleScene.exitAction;
        const std::int32_t drawY = cg::yobi::GetYobiActionField34(drawAction);
        const std::int32_t drawX = cg::yobi::GetYobiActionField30(drawAction);
        static_cast<void>(render::DrawText2_456670(
            static_cast<std::int16_t>(drawX + 23), static_cast<std::int16_t>(drawY + 40),
            2, 2, 0, L"观战结束" /* 原常量参考：0x00554184。 */, 0));
    }
}

// 原函数：0x0051D5B0。
void* __cdecl PrepareMapTransitionObservationState_51D5B0(session::ClientSession& session)
{
    const std::uint16_t current = session.WorldScene().mapEffects.scene.valueC8A73E;
    auto& effects = session.WorldScene().mapEffects.scene.valueC8A744;
    const auto low = static_cast<std::uint16_t>(effects);
    session.WorldScene().mapEffects.scene.valueC8A740 = current;
    const std::uint32_t gate = session.WorldScene().logoutToTownPending;
    effects = (effects & 0xFFFFu) | (static_cast<std::uint32_t>(low) << 16);

    if (gate != 0
        || cg::yobi::FindObservationGroupByMember_43F1F0(session, session.WorldScene().player->objectIndex)
            == nullptr) {
        const std::uint32_t currentGate = session.WorldScene().logoutToTownPending;
        session.WorldScene().observationTravelTransitionCount = 0;
        if (currentGate != 0) {
            ResumePlayerAfterObservation_51BEF0(session);
        }
    } else if (session.WorldScene().observationTravelTransitionCount == 0) {
        session.WorldScene().sceneState = 250;
        static_cast<void>(cg::yobi::SavePlayerObservationTravelSnapshot_440F50(session));
        ++session.WorldScene().observationTravelTransitionCount;
    } else {
        const std::uint32_t count = session.WorldScene().observationTravelTransitionCount;
        session.WorldScene().sceneState = 252;
        session.WorldScene().observationTravelTransitionCount = count + 1u;
    }
    return cg::yobi::ClearObservationGroups_43F230(session);
}

// 原 [0x469030,0x4691C9)：装载后可选重建第四平面，随后斜向扫描 tile。
std::int32_t __cdecl LoadAndDrawMapTiles_469030(session::ClientSession& session)
{
    const std::int32_t loadYEnd = session.WorldScene().map.yEnd;
    const std::int32_t loadXEnd = session.WorldScene().map.xEnd;
    const std::int32_t loadYStart = session.WorldScene().map.yStart;
    const std::int32_t loadXStart = session.WorldScene().map.xStart;
    const std::int32_t loadFloor = session.WorldScene().map.floor;
    const std::int32_t loadMapId = std::bit_cast<std::int32_t>(session.WorldScene().map.mapId);
    const std::int32_t loadResult = ReadMapCacheRectangle_468C40(session,
        loadMapId, loadFloor, loadXStart, loadYStart, loadXEnd, loadYEnd,
        session.WorldScene().map.data.tiles.data(), session.WorldScene().map.data.objects.data(), session.WorldScene().map.data.hits.data());
    if (loadResult >= 0) {
        const std::int32_t walkYEnd = session.WorldScene().map.yEnd;
        const std::int32_t walkXEnd = session.WorldScene().map.xEnd;
        const std::int32_t walkYStart = session.WorldScene().map.yStart;
        const std::int32_t walkXStart = session.WorldScene().map.xStart;
        static_cast<void>(BuildMapWalkability_46D9C0(session,
            walkXStart, walkYStart, walkXEnd, walkYEnd,
            session.WorldScene().map.data.tiles.data(), session.WorldScene().map.data.objects.data(), session.WorldScene().map.data.hits.data(),
            session.WorldScene().map.data.walkability.data()));
    }

    const std::int32_t yEnd = session.WorldScene().map.yEnd;
    const std::int32_t xStart = session.WorldScene().map.xStart;
    const std::int32_t spanY = session.WorldScene().map.spanY;
    // 原 X 符号修正后取投影 C，Y 三倍项后取 D，再完成乘 16。
    const std::int32_t rawX = (xStart + yEnd) * 64 - 64;
    const std::int32_t adjustedX = rawX - (rawX < 0 ? -1 : 0);
    const std::int32_t projectionX =
        std::bit_cast<std::int32_t>(session.WorldScene().map.projectionSourceC);
    std::int32_t baseX = (adjustedX >> 1) + projectionX;
    const std::int32_t yTriple = 3 * (yEnd - xStart - 1);
    const std::int32_t projectionY =
        std::bit_cast<std::int32_t>(session.WorldScene().map.projectionSourceD);
    const std::int32_t rawY = yTriple * 16;
    std::int32_t result = rawY - (rawY < 0 ? -1 : 0);
    std::int32_t drawY = (result >> 1) + projectionY;
    std::int32_t column = 0;
    std::int32_t row = spanY - 1;

    while (row >= 0) {
        std::int32_t scanRow = row;
        std::int32_t drawX = baseX;
        const std::int32_t diagonal = column - row;
        while (scanRow >= 0) {
            const std::int32_t scanColumn = diagonal + scanRow;
            if (scanColumn < 0) {
                break;
            }
            const std::int32_t index =
                scanColumn + scanRow * session.WorldScene().map.spanX;
            result = ResolveMapGraphicNumber_46CF00(
                session.WorldScene().map.data.tiles[static_cast<std::size_t>(index)]);
            if (result > 999 && drawX >= -32 && drawX < platform::gWindowWidth + 32 &&
                drawY >= -24 && drawY < platform::gWindowHeight + 24) {
                result = cg::render::DrawGraphic(
                    drawX, drawY, 5, result, 0, nullptr);
            }
            --scanRow;
            drawX -= 64;
        }
        if (column < session.WorldScene().map.spanX - 1) {
            ++column;
            baseX += 32;
        } else {
            --row;
            baseX -= 32;
        }
        drawY -= 24;
    }
    return result;
}

// 原 [0x4693F0,0x4697C9)：tile 扫描、obj 扫描与尺寸向上覆盖共用同一输出。
std::int32_t __cdecl BuildGraphicMapWalkability_4693F0(
    const std::int32_t xStart, const std::int32_t yStart,
    const std::int32_t xEnd, const std::int32_t yEnd,
    const std::uint16_t* tile, const std::uint16_t* obj,
    const std::uint16_t* hit, std::uint16_t* walk)
{
    std::memset(walk, 0, kMapBufferCells * sizeof(std::uint16_t));
    const std::int32_t width = xEnd - xStart;
    const std::int32_t height = yEnd - yStart;
    if (width < 1 || height < 1) {
        return 0;
    }

    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const std::int32_t index = y * width + x;
            const std::int32_t code = ResolveMapGraphicNumber_46CF00(tile[index]);
            std::uint16_t& value = walk[index];
            if (code > 999 || (code >= 60 && code <= 79)) {
                std::int32_t graphic = 0;
                std::uint16_t flag = 0;
                resource::GetGraphicMapNoIndex(code, &graphic);
                resource::GetGraphicFlag1(static_cast<std::uint32_t>(graphic), &flag);
                if (flag == 2) {
                    value = 2;
                } else if (flag == 0 && value != 2) {
                    value = 1;
                }
            } else if (code == 4) {
                value = 2;
            } else if (code == 2 || code == 5 || code == 6 ||
                       code == 9 || code == 10 ||
                       (code == 0 &&
                        (reinterpret_cast<const std::uint8_t*>(hit)[2 * index + 1] & 0x40u) != 0)) {
                if (value != 2) {
                    value = 1;
                }
            }
        }
    }

    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const std::int32_t index = y * width + x;
            const std::int32_t code = ResolveMapGraphicNumber_46CF00(obj[index]);
            std::uint16_t& value = walk[index];
            if (code > 999 || (code >= 60 && code <= 79)) {
                std::int32_t graphic = 0;
                std::uint16_t flag = 0;
                resource::GetGraphicMapNoIndex(code, &graphic);
                resource::GetGraphicFlag1(static_cast<std::uint32_t>(graphic), &flag);
                if (code > 999 && (flag == 0 || flag == 2)) {
                    std::uint16_t sx = 0;
                    std::uint16_t sy = 0;
                    resource::GetGraphicSxSy(
                        static_cast<std::uint32_t>(graphic), &sx, &sy);
                    const std::int32_t graphicWidth =
                        std::bit_cast<std::int16_t>(sx);
                    const std::int32_t graphicHeight =
                        std::bit_cast<std::int16_t>(sy);
                    for (std::int32_t row = 0; row < graphicHeight; ++row) {
                        for (std::int32_t col = 0; col < graphicWidth; ++col) {
                            if (y - row >= 0 && x + col < width) {
                                std::uint16_t& covered =
                                    walk[(y - row) * width + x + col];
                                if (flag == 2 || covered != 2) {
                                    covered = flag == 2 ? 2 : 1;
                                }
                            }
                        }
                    }
                } else if (flag == 2) {
                    value = 2;
                } else if (flag == 0 && value != 2) {
                    value = 1;
                }
            } else if (code == 4) {
                value = 2;
            } else if (code == 2 || code == 5 || code == 6 ||
                       code == 9 || code == 10) {
                if (value != 2) {
                    value = 1;
                }
            }
            if (obj[index] == 0 && tile[index] == 0 && value == 0) {
                value = 1;
            }
            if (reinterpret_cast<const std::uint8_t*>(hit)[2 * index] == 1) {
                value = 1;
            }
        }
    }
    return 2 * width;
}

// 原 [0x46D9C0,0x46DA72)：模式 1 使用 hit 高字节，其余完整委托 4693F0。
std::int32_t __cdecl BuildMapWalkability_46D9C0(session::ClientSession& session,
    const std::int32_t xStart, const std::int32_t yStart,
    const std::int32_t xEnd, const std::int32_t yEnd,
    const std::uint16_t* tile, const std::uint16_t* obj,
    const std::uint16_t* hit, std::uint16_t* walk)
{
    if (session.WorldScene().map.resourceMode != 1) {
        return BuildGraphicMapWalkability_4693F0(xStart, yStart, xEnd, yEnd, tile, obj, hit, walk);
    }
    std::memset(walk, 0, kMapBufferCells * sizeof(std::uint16_t));
    const std::int32_t width = xEnd - xStart;
    const std::int32_t remaining = yEnd - yStart;
    if (width < 1 || remaining < 1) {
        return remaining;
    }
    for (std::int32_t y = 0; y < remaining; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const std::int32_t index = y * width + x;
            if ((reinterpret_cast<const std::uint8_t*>(hit)[2 * index + 1] & 1u) != 0) {
                walk[index] = 1;
            }
        }
    }
    return 0;
}

// MHT01：原 [0x46AD00,0x46AD97)；先取齐 X/Y 边界，time 后 fresh 跨度，保低 BYTE/W16 发布与分类序。
std::int32_t __cdecl IsMapTransitionCellActive_46AD00(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    const std::int32_t left = session.WorldScene().map.xStart;
    const std::int32_t top = session.WorldScene().map.yStart;
    const std::int32_t localX = x - left;
    const std::int32_t localY = y - top;
    const std::int32_t category = GetCate_458EC0(&session.WorldScene().gameTime.value);
    const std::int32_t span = session.WorldScene().map.spanX;
    const std::int32_t index = span * localY + localX;
    const std::uint8_t value =
        static_cast<std::uint8_t>(session.WorldScene().map.data.hits[static_cast<std::size_t>(index)]);
    const bool isThree = value == 3;
    session.WorldScene().movement.lastDetectedCode = value;
    if (isThree || value == 9 || value == 11 || value == 13 || value == 10) {
        return 1;
    }
    if (value == 6) {
        return category == 3;
    }
    if (value == 7) {
        return category == 0 || category == 1;
    }
    return value == 8 && category == 2;
}

// 原 [0x4682E0, 0x468330)；GVC01去掉两次无消费者写入，保留参数与资源初始化顺序。
void __cdecl SetWorldMapMetadata_4682E0(
    session::ClientSession& session,
    std::uint32_t a1,
    std::int32_t a2,
    std::uint32_t a3,
    std::uint32_t a4,
    std::uint32_t,
    std::uint32_t,
    std::uint32_t a7,
    std::int32_t a8)
{
    session.WorldScene().map.width = a3;
    session.WorldScene().map.height = a4;
    session.WorldScene().map.mapId = a1;
    session.WorldScene().map.floor = a2;
    InitializeMapSceneResources_46DA80(session, a1, a2, a8, a7);
}

// 原 [0x46DA80, 0x46DAF5)；模式 1 的加载器必须保留调用次序。
void __cdecl InitializeMapSceneResources_46DA80(
    session::ClientSession& session,
    std::uint32_t a1,
    std::int32_t a2,
    std::int32_t a3,
    std::uint32_t a4)
{
    audio::ResetSpatialSoundSources_52CD40(session);
    session.WorldScene().map.resourceMapId = a1;
    session.WorldScene().map.resourceMode = a4;
    session.WorldScene().map.resourceFloor = a2;
    if (a4 != 1) {
        return;
    }

    const std::int32_t selected = a3 == -1 ? a2 : a3;
    session.WorldScene().map.selectedResourceSnapshot = selected;
    session.WorldScene().map.selectedResourceMirror = selected;
    LoadCutMapData_46DB00(session, selected);
    LoadAutoMapColorData_46DC90(session, selected);
    cg::yobi::ClearRegisteredMapActions_46DD40(session);
}

// 原 [0x46A9E0, 0x46A9F4)；依次清三槽并返回完整 32 位零。
std::int32_t __cdecl ResetPendingPathEvent_46A9E0(session::ClientSession& session)
{
    session.WorldScene().movement.pendingEventActive = 0;
    session.WorldScene().movement.pendingEventSteps = 0;
    session.WorldScene().movement.pendingEventType = 0;
    return 0;
}

// PDH01：原 [0x46AA00,0x46AB56)；X/Y 字段取样后先 Y 更新，两整数差再落 F32，保早退 Y/pending 序。
std::int32_t __cdecl DetectPendingPathEvents_46AA00(session::ClientSession& session)
{
    std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount) <= 0) {
        return y;
    }

    std::int32_t step = 0;
    std::int32_t result = 0;
    std::int32_t previousX = x;
    std::int32_t previousY = y;
    for (;;) {
        const std::int16_t direction =
            std::bit_cast<std::int16_t>(
                session.WorldScene().movement.pendingDirections[static_cast<std::size_t>(step)]);
        const std::int32_t deltaX =
            gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].x;
        const std::int32_t deltaY =
            gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].y;
        y += deltaY;
        x += deltaX;
        const std::int32_t differenceYInt = y - previousY;
        const std::int32_t differenceXInt = x - previousX;
        const float differenceY = static_cast<float>(differenceYInt);
        const float differenceX = static_cast<float>(differenceXInt);
        const std::int32_t heading = std::bit_cast<std::int32_t>(
            static_cast<std::uint32_t>(
                GetEightWayMapDirection_46CDF0(differenceX, differenceY)));

        if (IsDirectionalMapTransitionCell_46AE60(session, x, y) != 0) {
            result = 1;
            session.WorldScene().movement.pendingEventSteps = static_cast<std::int16_t>(step);
            session.WorldScene().movement.pendingEventActive = 1;
            session.WorldScene().movement.pendingEventType = 3;
            session.WorldScene().movement.transitionHeading = std::bit_cast<std::uint32_t>(heading);
            if (heading < 0) {
                session.WorldScene().movement.transitionHeading = std::bit_cast<std::uint32_t>(heading) + 8U;
            }
            --step;
            break;
        }
        if (IsMapTransitionCellActive_46AD00(session, x, y) != 0) {
            result = 1;
            const std::int32_t nextStep = step + 1;
            session.WorldScene().movement.pendingEventActive = 1;
            session.WorldScene().movement.pendingEventSteps = static_cast<std::int16_t>(nextStep);
            session.WorldScene().movement.pendingEventType = 1;
            break;
        }
        // 原4B0F10不读参数；直接使用UI同一零返回入口。
        if (ui::detail::WindowElement_ReturnZero(ui::NativeElementKey(0), 0) != 0) {
            result = 1;
            const std::int32_t nextStep = step + 1;
            session.WorldScene().movement.pendingEventActive = 1;
            session.WorldScene().movement.pendingEventSteps = static_cast<std::int16_t>(nextStep);
            session.WorldScene().movement.pendingEventType = 2;
            break;
        }
        ++step;
        previousX = x;
        previousY = y;
        if (step >= std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount)) {
            break;
        }
    }

    if (step < 2 && result != 0) {
        ++step;
        session.WorldScene().movement.pathCount = 0;
        session.WorldScene().movement.pendingDirectionCount = static_cast<std::uint16_t>(step);
    }
    return result;
}

// 原 [0x46BC90,0x46BCE4)：先减路径数量，剩余项按方向、X、Y 原序左移。
void __cdecl PopPlayerMovementPath_46BC90(session::ClientSession& session)
{
    if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount) <= 0) {
        return;
    }
    --session.WorldScene().movement.pathCount;
    const std::int32_t remaining =
        std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount);
    for (std::int32_t index = 0; index < remaining; ++index) {
        const std::size_t position = static_cast<std::size_t>(index);
        session.WorldScene().movement.pathDirections[position] = session.WorldScene().movement.pathDirections[position + 1];
        session.WorldScene().movement.pathX[position] = session.WorldScene().movement.pathX[position + 1];
        session.WorldScene().movement.pathY[position] = session.WorldScene().movement.pathY[position + 1];
    }
}

// 原 [0x46ABD0,0x46AC0A)：逐项搬路径方向，再消耗三平面首项。
void __cdecl QueueNextMovementDirections_46ABD0(session::ClientSession& session)
{
    for (std::int32_t iteration = 0; iteration < 2; ++iteration) {
        if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount) <= 0) {
            break;
        }
        const std::int16_t count = std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount);
        const std::uint16_t direction = session.WorldScene().movement.pathDirections[0];
        const std::uint16_t nextCount =
            static_cast<std::uint16_t>(session.WorldScene().movement.pendingDirectionCount + 1U);
        session.WorldScene().movement.pendingDirections[static_cast<std::size_t>(count)] = direction;
        session.WorldScene().movement.pendingDirectionCount = nextCount;
        PopPlayerMovementPath_46BC90(session);
    }
}

// 原函数：0x0046AC10。
std::uint16_t SendPendingMovementDirections_46AC10(session::ClientSession& session)
{
    const std::uint16_t count = session.WorldScene().movement.pendingDirectionCount;
    if (std::bit_cast<std::int16_t>(count) <= 0) {
        return count;
    }
    std::int32_t index = 0;
    for (;;) {
        const std::int16_t direction = std::bit_cast<std::int16_t>(
            session.WorldScene().movement.pendingDirections[static_cast<std::size_t>(index)]);
        const std::uint32_t encoded = EncodeMovementDirectionByte_46BD20(direction, 0);
        const std::int16_t remaining = std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount);
        session.WorldScene().moveDirectionText[static_cast<std::size_t>(index)] =
            std::bit_cast<char>(static_cast<std::uint8_t>(encoded));
        ++index;
        if (index >= remaining) {
            break;
        }
    }
    if (session.WorldScene().partyActive != 0) {
        const std::uint32_t flags = ReadPlayerFlags18A(session);
        if ((flags & 0x100u) == 0) {
            return static_cast<std::uint16_t>(flags);
        }
    }
    session.WorldScene().moveDirectionText[static_cast<std::size_t>(index)] = '\0';
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    return static_cast<std::uint16_t>(
        SendCurrentPlayerMovementPath_50C8D0(session, x, y, session.WorldScene().moveDirectionText.data()));
}

// 原 [0x46BCF0,0x46BD1D)：正数量减一后将剩余方向原地左移。
void __cdecl PopPendingMovementDirection_46BCF0(session::ClientSession& session)
{
    if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount) <= 0) {
        return;
    }
    --session.WorldScene().movement.pendingDirectionCount;
    const std::int32_t remaining =
        std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount);
    for (std::int32_t index = 0; index < remaining; ++index) {
        const std::size_t position = static_cast<std::size_t>(index);
        session.WorldScene().movement.pendingDirections[position] =
            session.WorldScene().movement.pendingDirections[position + 1];
    }
}

// 原 [0x46ADA0,0x46AE53)：type 1 当次读取探测值，发送后更新请求状态。
void* __cdecl RequestDetectedMapTransition_46ADA0(session::ClientSession& session)
{
    static_cast<void>(RestorePlayerMovementSnapshot_4681B0(session));

    const std::uint16_t sequenceLow =
        static_cast<std::uint16_t>(session.WorldScene().mapTransitionRequestSequence);
    session.WorldScene().movement.transitionRequestPending = 1;
    session.WorldScene().movement.inputBlocked = 1;
    session.WorldScene().pendingMapTransitionSequence = sequenceLow;

    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    const std::int32_t detectedCode =
        std::bit_cast<std::int16_t>(session.WorldScene().movement.lastDetectedCode);
    const std::uint32_t sequence = session.WorldScene().mapTransitionRequestSequence;
    static_cast<void>(session.Connection().SendMapTransitionRequest(detectedCode,
        std::bit_cast<std::int32_t>(sequence),
        x,
        y,
        -1));

    const std::uint32_t nextSequence = session.WorldScene().mapTransitionRequestSequence + 1U;
    session.WorldScene().sceneState = 200;
    session.WorldScene().mapTransitionRequestSequence = nextSequence;
    void* const result = PrepareMapTransitionObservationState_51D5B0(session);
    session.WorldScene().mapTransitionObservationPrepared = 1;
    session.WorldScene().mapTransitionReplyPending = 1;
    session.WorldScene().mapRectangleRequestPending = 1;
    session.WorldScene().mapTransitionAwaitingRectangle = 0;
    session.WorldScene().mapNameReceivedDuringTransition = 0;
    return result;
}

// 原 [0x46AB60,0x46ABCD)：先分发，再只清 active/countdown。
std::int32_t __cdecl DispatchPendingPathEvent_46AB60(session::ClientSession& session)
{
    if (session.WorldScene().movement.pendingEventActive == 0) {
        return 0;
    }
    if (session.WorldScene().movement.reachedTarget != 0) {
        if (session.WorldScene().movement.pendingEventSteps > 0) {
            --session.WorldScene().movement.pendingEventSteps;
            if (session.WorldScene().movement.pendingEventSteps > 0) {
                return 0;
            }
        }
    } else if (session.WorldScene().movement.pendingEventSteps > 0) {
        return 0;
    }

    switch (session.WorldScene().movement.pendingEventType) {
    case 1:
        RequestDetectedMapTransition_46ADA0(session);
        break;
    case 2:
        RequestPlayerCoordinateSynchronization_46AC90(session);
        break;
    case 3:
        RequestDirectionalMapTransition_46AEA0(session);
        break;
    default:
        break;
    }
    session.WorldScene().movement.pendingEventActive = 0;
    session.WorldScene().movement.pendingEventSteps = 0;
    return 1;
}

// 原 [0x46AC90,0x46AD00)：临时 CryptInt 赋值后发送玩家坐标。
network::SendResult __cdecl RequestPlayerCoordinateSynchronization_46AC90(session::ClientSession& session)
{
    static_cast<void>(RestorePlayerMovementSnapshot_4681B0(session));

    // 原temporary{}的reserved零初值只在临时对象内，不发布；整数赋值仍一次RNG。
    session.WorldScene().map.crypt->coordinateSyncPending = std::int32_t{1};

    session.WorldScene().movement.inputBlocked = 1;
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    return session.Connection().SendPlayerCoordinates(x, y);
}

// 原 [0x46AEA0,0x46AF24)：恢复地图后发送五整数请求，重读序号再自增。
std::int32_t __cdecl RequestDirectionalMapTransition_46AEA0(session::ClientSession& session)
{
    static_cast<void>(RestorePlayerMovementSnapshot_4681B0(session));

    const std::uint32_t mapValue = session.WorldScene().movement.transitionHeading;
    const std::uint16_t sequenceLow = static_cast<std::uint16_t>(session.WorldScene().mapTransitionRequestSequence);
    session.WorldScene().movement.directionalTransitionPending = 1;
    session.WorldScene().movement.inputBlocked = 1;
    session.WorldScene().pendingDirectionalTransitionSequence = sequenceLow;

    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    const std::uint32_t sequence = session.WorldScene().mapTransitionRequestSequence;
    static_cast<void>(session.Connection().SendMapTransitionRequest(2,
        std::bit_cast<std::int32_t>(sequence),
        x,
        y,
        std::bit_cast<std::int32_t>(mapValue)));

    const std::uint32_t nextSequence = session.WorldScene().mapTransitionRequestSequence + 1U;
    session.WorldScene().mapTransitionRequestSequence = nextSequence;
    return std::bit_cast<std::int32_t>(nextSequence);
}

// 原 [0x468F30, 0x468F6F)；保持十二次 W32 写入的指令顺序。
std::int32_t __cdecl ResetMapProjectionState_468F30(session::ClientSession& session)
{
    session.WorldScene().map.projectionOffsetX = 0;
    session.WorldScene().map.projectionOffsetY = 0;
    session.WorldScene().map.projectionSourceA = 0;
    session.WorldScene().map.projectionSourceB = 0;
    session.WorldScene().map.projectionSnapshotA = 0;
    session.WorldScene().map.projectionSnapshotB = 0;
    session.WorldScene().map.projectionSourceC = 0;
    session.WorldScene().map.projectionSourceD = 0;
    session.WorldScene().map.projectionSnapshotC = 0;
    session.WorldScene().map.projectionSnapshotD = 0;
    return 0;
}

// 原 [0x468F70,0x468FE4)；F32 局部投影、加 0.5 后截断，依次发布 X/Y 及两槽。
std::int64_t __cdecl InitializeMapProjectionOrigin_468F70(session::ClientSession& session)
{
    float x;
    float y;
    ProjectWorldToScreen_46CE30(session, 0.0F, 0.0F, &x, &y);
    const std::int64_t projectedX = static_cast<std::int64_t>(
        x + 0.5);
    const double roundedY = y + 0.5;
    session.WorldScene().map.projectionSourceA = static_cast<std::uint32_t>(projectedX);
    const std::int64_t projectedY = static_cast<std::int64_t>(roundedY);
    session.WorldScene().map.projectionSourceC = static_cast<std::uint32_t>(projectedX);
    session.WorldScene().map.projectionSnapshotA = static_cast<std::uint32_t>(projectedX);
    session.WorldScene().map.projectionSourceB = static_cast<std::uint32_t>(projectedY);
    session.WorldScene().map.projectionSourceD = static_cast<std::uint32_t>(projectedY);
    session.WorldScene().map.projectionSnapshotB = static_cast<std::uint32_t>(projectedY);
    session.WorldScene().map.projectionOffsetX = 0;
    session.WorldScene().map.projectionOffsetY = 0;
    return projectedY;
}

// 原 [0x46CF20, 0x46CF57)；两段顺序填值，返回原生表一过尾指针。
std::int32_t* __cdecl InitializeMapGraphicNumberTable_46CF20()
{
    for (std::int32_t index = 0; index < 20000; ++index) {
        gMapGraphicNumbersC35010[index] = index;
    }
    for (std::int32_t index = 20000; index < 65536; ++index) {
        gMapGraphicNumbersC35010[index] = index + 200000;
    }
    return gMapGraphicNumbersC35010 + 65536;
}

// PDH01：原 [0x46B580,0x46B5B3)；先算 Y/X 两整数差，再依次落 F32，透传方向 S64。
std::int64_t __cdecl GetMapDirectionBetweenPoints_46B580(
    const std::int32_t first,
    const std::int32_t second,
    const std::int32_t third,
    const std::int32_t fourth)
{
    const std::int32_t differenceYInt = fourth - second;
    const std::int32_t differenceXInt = third - first;
    const float differenceY = static_cast<float>(differenceYInt);
    const float differenceX = static_cast<float>(differenceXInt);
    return GetEightWayMapDirection_46CDF0(differenceX, differenceY);
}

// 原 [0x46B5C0,0x46B6F0)：两次阻挡探测后覆写当前路径末项，计数不增长。
std::int32_t __cdecl MergePathTailIntoDiagonalStep_46B5C0(
    session::ClientSession& session,
    const std::int32_t x, const std::int32_t y,
    const std::int32_t firstX, const std::int32_t firstY,
    const std::int32_t secondX, const std::int32_t secondY)
{
    if ((secondX == 0 && secondY == 0) ||
        (firstX == 0 && firstY == 0)) {
        return 0;
    }
    const std::int32_t combinedX = firstX + secondX;
    if (combinedX != 1 && combinedX != -1) {
        return 0;
    }
    const std::int32_t combinedY = firstY + secondY;
    if (combinedY != 1 && combinedY != -1) {
        return 0;
    }

    std::uint16_t direction = 0;
    for (; direction < gDirectionDeltas55D9DC.size(); ++direction) {
        if (gDirectionDeltas55D9DC[direction].x == combinedX &&
            gDirectionDeltas55D9DC[direction].y == combinedY) {
            break;
        }
    }
    const std::int32_t plusX =
        gDirectionDeltas55D9DC[(direction + 1U) & 7U].x;
    const std::int32_t plusY =
        gDirectionDeltas55D9DC[(direction + 1U) & 7U].y;
    const std::int32_t minusX =
        gDirectionDeltas55D9DC[(direction - 1U) & 7U].x;
    const std::int32_t minusY =
        gDirectionDeltas55D9DC[(direction - 1U) & 7U].y;
    const std::int32_t firstBlocked =
        IsMapCellBlocked_469810(session, x + plusX - secondX, y + plusY - secondY);
    const std::int32_t secondBlocked =
        IsMapCellBlocked_469810(session, x + minusX - secondX, y + minusY - secondY);
    if (firstBlocked != 0 || secondBlocked != 0) {
        return 0;
    }

    const std::uint16_t last =
        static_cast<std::uint16_t>(session.WorldScene().movement.pathCount - 1U);
    const std::size_t index = static_cast<std::size_t>(
        std::bit_cast<std::int16_t>(last));
    session.WorldScene().movement.pathX[index] = static_cast<std::uint16_t>(x + firstX);
    session.WorldScene().movement.pathDirections[index] = direction;
    session.WorldScene().movement.pathY[index] = static_cast<std::uint16_t>(y + firstY);
    session.WorldScene().movement.pathCount = static_cast<std::uint16_t>(last + 1U);
    return 1;
}

// 原函数：0x0046B6F0。
std::int32_t BuildPlayerMovementPath_46B6F0(session::ClientSession& session)
{
    const std::int32_t targetX =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->moveTargetX);
    const std::int32_t targetY =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->moveTargetY);
    std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::array<std::int32_t, 3> offsets {0, 1, -1};
    std::int32_t accumulatedX = 0;
    std::int32_t accumulatedY = 0;
    session.WorldScene().movement.finalFacingDirection = 0xFFFFu;
    if (x == targetX && y == targetY) {
        return 0;
    }
    const float initialY = static_cast<float>(targetY - y);
    const float initialX = static_cast<float>(targetX - x);
    const std::int32_t initialDirection = static_cast<std::int32_t>(
        GetEightWayMapDirection_46CDF0(initialX, initialY));
    session.WorldScene().movement.pathCount = 0;

    while (x != targetX || y != targetY) {
        if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount) >= 100) {
            session.WorldScene().movement.pathCount = 0;
            return targetY;
        }
        const float differenceY = static_cast<float>(targetY - y);
        const float differenceX = static_cast<float>(targetX - x);
        const std::int32_t desired = static_cast<std::int32_t>(
            GetEightWayMapDirection_46CDF0(differenceX, differenceY));
        if (desired != initialDirection
            && desired != ((initialDirection + 1) & 7)
            && desired != ((initialDirection - 1) & 7)) {
            break;
        }

        bool advanced = false;
        for (const std::int32_t offset : offsets) {
            std::int32_t direction = (desired + offset) & 7;
            if (direction != initialDirection
                && direction != ((initialDirection + 1) & 7)
                && direction != ((initialDirection - 1) & 7)) {
                continue;
            }
            std::int32_t deltaY =
                gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].y;
            std::int32_t deltaX =
                gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].x;
            const std::int32_t nextY = y + deltaY;
            const std::int32_t nextX = x + deltaX;
            if (IsMapCellBlocked_469810(session, nextX, nextY) != 0) {
                if (nextX == targetX && nextY == targetY && (direction & 1) == 0) {
                    break;
                }
                continue;
            }
            if ((direction & 1) != 0) {
                const std::int32_t plusDirection = (direction + 1) & 7;
                const std::int32_t minusDirection = (direction - 1) & 7;
                const std::int32_t plusY = gDirectionDeltas55D9DC[
                    static_cast<std::size_t>(plusDirection)].y;
                const std::int32_t plusX = gDirectionDeltas55D9DC[
                    static_cast<std::size_t>(plusDirection)].x;
                const std::int32_t minusX = gDirectionDeltas55D9DC[
                    static_cast<std::size_t>(minusDirection)].x;
                const std::int32_t minusY = gDirectionDeltas55D9DC[
                    static_cast<std::size_t>(minusDirection)].y;
                const std::int32_t plusNextX = x + plusX;
                const std::int32_t plusNextY = y + plusY;
                const std::int32_t plusBlocked = IsMapCellBlocked_469810(session, plusNextX, plusNextY);
                const std::int32_t minusNextX = x + minusX;
                const std::int32_t minusNextY = y + minusY;
                const std::int32_t minusBlocked = IsMapCellBlocked_469810(session, minusNextX, minusNextY);
                if (plusBlocked != 0) {
                    if (minusBlocked != 0) {
                        break;
                    }
                    if (MergePathTailIntoDiagonalStep_46B5C0(session,
                            x, y, minusX, minusY, accumulatedX, accumulatedY) != 0) {
                        accumulatedX += minusX;
                        accumulatedY += minusY;
                    } else {
                        const std::uint16_t count = session.WorldScene().movement.pathCount;
                        const std::size_t index = static_cast<std::size_t>(
                            std::bit_cast<std::int16_t>(count));
                        session.WorldScene().movement.pathDirections[index] =
                            static_cast<std::uint16_t>(minusDirection);
                        session.WorldScene().movement.pathX[index] = static_cast<std::uint16_t>(x + minusX);
                        session.WorldScene().movement.pathY[index] = static_cast<std::uint16_t>(y + minusY);
                        session.WorldScene().movement.pathCount = static_cast<std::uint16_t>(count + 1u);
                        accumulatedX = 0;
                        accumulatedY = 0;
                    }
                    deltaX -= minusX;
                    deltaY -= minusY;
                    direction = static_cast<std::int32_t>(
                        GetMapDirectionBetweenPoints_46B580(0, 0, deltaX, deltaY));
                    x = minusNextX;
                    y = minusNextY;
                } else if (minusBlocked != 0) {
                    if (MergePathTailIntoDiagonalStep_46B5C0(session,
                            x, y, plusX, plusY, accumulatedX, accumulatedY) != 0) {
                        accumulatedX += plusX;
                        accumulatedY += plusY;
                    } else {
                        const std::uint16_t count = session.WorldScene().movement.pathCount;
                        const std::size_t index = static_cast<std::size_t>(
                            std::bit_cast<std::int16_t>(count));
                        // 原+1侧绕行先写X，不能与另一侧的方向优先写序合并。
                        session.WorldScene().movement.pathX[index] = static_cast<std::uint16_t>(x + plusX);
                        session.WorldScene().movement.pathDirections[index] =
                            static_cast<std::uint16_t>(plusDirection);
                        session.WorldScene().movement.pathY[index] = static_cast<std::uint16_t>(y + plusY);
                        session.WorldScene().movement.pathCount = static_cast<std::uint16_t>(count + 1u);
                        accumulatedX = 0;
                        accumulatedY = 0;
                    }
                    deltaX -= plusX;
                    deltaY -= plusY;
                    direction = static_cast<std::int32_t>(
                        GetMapDirectionBetweenPoints_46B580(0, 0, deltaX, deltaY));
                    x = plusNextX;
                    y = plusNextY;
                }
            }
            if (MergePathTailIntoDiagonalStep_46B5C0(session, x, y, deltaX, deltaY, accumulatedX, accumulatedY) != 0) {
                x += deltaX;
                y += deltaY;
                accumulatedX += deltaX;
                accumulatedY += deltaY;
            } else {
                const std::uint16_t count = session.WorldScene().movement.pathCount;
                const std::size_t index = static_cast<std::size_t>(
                    std::bit_cast<std::int16_t>(count));
                x += deltaX;
                y += deltaY;
                session.WorldScene().movement.pathDirections[index] = static_cast<std::uint16_t>(direction);
                accumulatedX = deltaX;
                session.WorldScene().movement.pathX[index] = static_cast<std::uint16_t>(x);
                session.WorldScene().movement.pathY[index] = static_cast<std::uint16_t>(y);
                session.WorldScene().movement.pathCount = static_cast<std::uint16_t>(count + 1u);
                accumulatedY = deltaY;
            }
            advanced = true;
            break;
        }
        if (!advanced) {
            break;
        }
    }

    const std::int32_t remainingX = targetX - x;
    if (remainingX != 0) {
        const std::int32_t step = remainingX > 0 ? 1 : -1;
        for (;;) {
            const std::int32_t nextX = x + step;
            if (IsMapCellBlocked_469810(session, nextX, y) != 0 || x == targetX) {
                break;
            }
            x = nextX;
            const std::size_t index = static_cast<std::size_t>(
                std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount));
            const std::uint16_t direction =
                static_cast<std::uint16_t>(GetMapDirectionBetweenPoints_46B580(0, 0, step, 0));
            // 轴补走先发布递增后的计数，再写三表，且到达后仍探测一次。
            ++session.WorldScene().movement.pathCount;
            session.WorldScene().movement.pathDirections[index] = direction;
            session.WorldScene().movement.pathX[index] = static_cast<std::uint16_t>(x);
            session.WorldScene().movement.pathY[index] = static_cast<std::uint16_t>(y);
        }
    }
    const std::int32_t remainingY = targetY - y;
    if (remainingY != 0) {
        const std::int32_t step = remainingY > 0 ? 1 : -1;
        for (;;) {
            const std::int32_t nextY = y + step;
            if (IsMapCellBlocked_469810(session, x, nextY) != 0 || y == targetY) {
                break;
            }
            y = nextY;
            const std::size_t index = static_cast<std::size_t>(
                std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount));
            const std::uint16_t direction =
                static_cast<std::uint16_t>(GetMapDirectionBetweenPoints_46B580(0, 0, 0, step));
            ++session.WorldScene().movement.pathCount;
            session.WorldScene().movement.pathDirections[index] = direction;
            session.WorldScene().movement.pathX[index] = static_cast<std::uint16_t>(x);
            session.WorldScene().movement.pathY[index] = static_cast<std::uint16_t>(y);
        }
    }
    if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount) > 0
        && (x != targetX || y != targetY)) {
        const float differenceY = static_cast<float>(targetY - y);
        const float differenceX = static_cast<float>(targetX - x);
        const std::int32_t direction = static_cast<std::int32_t>(
            GetEightWayMapDirection_46CDF0(differenceX, differenceY));
        session.WorldScene().movement.finalFacingDirection = static_cast<std::uint16_t>(direction);
        return direction;
    }
    return targetY;
}

// 原 [0x46BD20,0x46BD32)：AL 加法不改变先装入 EAX 的 mode 高 24 位。
std::uint32_t __cdecl EncodeMovementDirectionByte_46BD20(
    const std::int32_t value, const std::int32_t mode)
{
    const std::uint8_t low = static_cast<std::uint8_t>(value);
    const std::uint8_t result =
        static_cast<std::uint8_t>(low + (mode == 0 ? 0x61 : 0x41));
    return (static_cast<std::uint32_t>(mode) & 0xFFFFFF00U) | result;
}

// 原 [0x50C8D0,0x50C8F5)：先采独立 W32，再传文本、Y、X 与所属 socket。
network::SendResult __cdecl SendCurrentPlayerMovementPath_50C8D0(
    session::ClientSession& session,
    const std::int32_t x, const std::int32_t y,
    const char* const text)
{
    const std::int32_t fourth = std::bit_cast<std::int32_t>(session.WorldScene().movementPathFourth);
    return session.Connection().SendPlayerMovementPath(x, y, cg::text::FromGbkWide(text), fourth);
}

// 原 [0x4D3170,0x4D317B)：仅将 0x581800 写为 -1 后返回。
void ResetCurrentDialogType_4D3170(session::ClientSession& session)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    npcDialog.type = -1;
}

} // namespace detail


namespace detail {

std::int16_t ReadPetFollowIndex(session::ClientSession& session, const std::size_t position) noexcept
{
    return std::bit_cast<std::int16_t>(session.WorldScene().petFollowOrder[position]);
}

// 原函数：0x0046A990。
void RebuildPartyFollowOrder_46A990(session::ClientSession& session)
{
    if (session.WorldScene().partyActive == 0) {
        return;
    }
    session.WorldScene().petFollowOrder.fill(0xFFFFu);
    std::size_t output = 0;
    for (std::size_t index = 0; index < session.WorldScene().petMapSlots.size(); ++index) {
        const auto& slot = session.WorldScene().petMapSlots[index];
        if (slot.flags != 0 && slot.action != nullptr) {
            session.WorldScene().petFollowOrder[output] = static_cast<std::uint16_t>(index);
            ++output;
        }
    }
}

void ResetMapFollowersFromPath(session::ClientSession& session, cg::yobi::YobiAction* const leader)
{
    for (std::int32_t i = 1; i < 5; ++i) {
        auto& slot = session.WorldScene().petMapSlots[static_cast<std::size_t>(i)];
        if (slot.flags != 0) {
            const bool isPlayer = slot.objectIndex == session.WorldScene().player->objectIndex;
            cg::yobi::ResetMapFollowerFromPath(session,
                leader, i, slot.action, isPlayer, &session.WorldScene().player->direction);
        }
    }
}

// 原函数：0x0046AFE0。
void PropagatePartyFollowerPath_46AFE0(session::ClientSession& session, const std::int32_t index, std::int32_t x, std::int32_t y)
{
    cg::yobi::YobiAction* const first = session.WorldScene().petMapSlots[0].action;
    if (first == nullptr || !cg::yobi::IsMapActorIdleAtTarget(first)) {
        return;
    }
    std::int32_t previous = index - 1;
    for (; previous >= 0; --previous) {
        const auto& slot = session.WorldScene().petMapSlots[static_cast<std::size_t>(previous)];
        if (slot.flags != 0 && slot.action != nullptr) {
            break;
        }
    }
    if (previous >= 0 && cg::yobi::AreMapActorTargetsAdjacent(
            session.WorldScene().petMapSlots[static_cast<std::size_t>(previous)].action,
            session.WorldScene().petMapSlots[static_cast<std::size_t>(index)].action)) {
        return;
    }
    session.WorldScene().map.partyCatchUpRateBits = 0x3F800000u;
    for (std::int32_t i = index; i < 5; ++i) {
        auto& slot = session.WorldScene().petMapSlots[static_cast<std::size_t>(i)];
        if (slot.flags != 0) {
            cg::yobi::YobiAction* const action = slot.action;
            if (action != nullptr) {
                std::int32_t nextX;
                std::int32_t nextY;
                cg::yobi::ReadMapActorTarget(action, slot.action, &nextX, &nextY);
                cg::yobi::AppendMapActorPathPoint_441F60(action, x, y);
                x = nextX;
                y = nextY;
            }
        }
    }
}

// 原函数：0x0051B0F0。
void DetachPartyMapActions_51B0F0(session::ClientSession& session)
{
    for (auto& slot : session.WorldScene().petMapSlots) {
        slot.action = nullptr;
    }
}

// 原函数：0x0051B080。
cg::yobi::YobiAction* ClearPartyMembershipState_51B080(session::ClientSession& session)
{
    for (auto& slot : session.WorldScene().petMapSlots) {
        if (slot.flags != 0) {
            if (slot.objectIndex == session.WorldScene().player->objectIndex) {
                cg::yobi::YobiAction* const action = slot.action;
                if (action != nullptr) {
                    cg::yobi::ClearMapActorPathCount(action);
                }
                ClearPlayerPartyMembership_51A5F0(session);
            } else {
                const std::uint32_t flags = ReadPlayerFlags18A(session);
                if ((flags & 0x100u) != 0) {
                    cg::yobi::YobiAction* const action = slot.action;
                    if (action != nullptr) {
                        cg::yobi::ClearMapActorPathCount(action);
                    }
                }
                ClearWorldActorPartyMembership_442C70(slot.action);
            }
        }
        slot.flags = 0;
        slot.objectIndex = 0;
        slot.action = nullptr;
    }
    return ClearPlayerLeaderMarker_51A5B0(session);
}

// 原函数：0x0046A5A0。
void AppendFirstFollowerPathPoint_46A5A0(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    if (session.WorldScene().partyActive == 0) {
        return;
    }
    // 原FDA88A一次W32取样，复用同一已证跨字段边界。
    const std::uint32_t flags = ReadPlayerFlags18A(session);
    if ((flags & 0x100u) == 0) {
        return;
    }
    const std::int16_t index = std::bit_cast<std::int16_t>(session.WorldScene().petFollowOrder[1]);
    if (index < 0) {
        return;
    }
    cg::yobi::YobiAction* const action =
        session.WorldScene().petMapSlots[static_cast<std::size_t>(index)].action;
    cg::yobi::AppendMapActorPathPoint_441F60(action, x, y);
}

// 原函数：0x0046A940。
void AdvancePlayerLeaderFollowers_46A940(session::ClientSession& session)
{
    if (session.WorldScene().partyActive == 0) {
        return;
    }
    const std::uint32_t flags = ReadPlayerFlags18A(session);
    if ((flags & 0x100u) == 0) {
        return;
    }
    for (std::size_t position = 1; position < session.WorldScene().petFollowOrder.size(); ++position) {
        const std::int16_t index =
            std::bit_cast<std::int16_t>(session.WorldScene().petFollowOrder[position]);
        if (index < 0) {
            break;
        }
        cg::yobi::YobiAction* const action =
            session.WorldScene().petMapSlots[static_cast<std::size_t>(index)].action;
        cg::yobi::StepMapActorMovement_442730(action);
    }
}

// 原函数：0x0046F680。
std::uint8_t UpdateMapMouseTargetAndButtons_46F680(session::ClientSession& session)
{
    if (!platform::IsSessionInputTarget(session)) {
        auto& movement = session.WorldScene().movement;
        movement.targetLeftClick = 0;
        movement.targetLeftHeld = 0;
        movement.targetInteractionClick = 0;
        movement.targetRightHeld = 0;
        return 0;
    }
    const float mouseY = static_cast<float>(
        static_cast<std::int32_t>(session.UiFrame().mouse.state->mouseY));
    const float mouseX = static_cast<float>(
        static_cast<std::int32_t>(session.UiFrame().mouse.state->mouseX));
    float projectedX;
    float projectedY;
    static_cast<void>(
        ProjectScreenToWorld_46CE80(session, mouseX, mouseY, &projectedX, &projectedY));
    const std::int32_t pixelX = static_cast<std::int32_t>(
        static_cast<std::int64_t>(projectedX + 0.5));
    const double biasedY = projectedY + 0.5;
    session.WorldScene().movement.mouseWorldPixelX = pixelX;
    const std::int32_t pixelY =
        static_cast<std::int32_t>(static_cast<std::int64_t>(biasedY));
    const std::int32_t adjustedX = pixelX + 32;
    session.WorldScene().movement.mouseWorldPixelY = pixelY;
    const std::int32_t targetY = (pixelY + 32) / 64;
    session.WorldScene().movement.cursorTargetY = targetY;
    const std::int32_t snappedY = targetY * 64;
    const std::int32_t targetX = adjustedX / 64;
    session.WorldScene().movement.cursorTargetX = targetX;
    const float gridY = static_cast<float>(snappedY);
    const float gridX = static_cast<float>(targetX * 64);
    ProjectWorldToScreen_46CE30(session, gridX, gridY, &projectedX, &projectedY);
    session.WorldScene().movement.targetLeftClick = 0;
    session.WorldScene().movement.targetLeftHeld = 0;
    session.WorldScene().movement.targetInteractionClick = 0;
    session.WorldScene().movement.targetRightHeld = 0;

    if ((session.UiFrame().mouse.state->mouseY < platform::gWindowHeight - 24)
        && ((*reinterpret_cast<const unsigned char*>(
                    &session.UiFrame().mouse.state->valueD68DB4) < 212
                && ui::WindowItemDrag_ReadIndex(session) < 0)
            || session.WorldScene().movement.targetDrawOverride != 0 || session.WorldScene().movement.targetInputAndDrawOverride != 0 || session.WorldScene().mapNotice.inputAndDrawOverride != 0)
        && session.WorldScene().movement.continuousMovementActive == 0) {
        render::GraphicDescriptor16 descriptor {};
        const std::uint32_t color = 0xFFFFFFFFu;
        descriptor.color = color;
        descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
        const std::int32_t drawY = static_cast<std::int32_t>(
            static_cast<std::int64_t>(projectedY + 0.5));
        const std::int32_t drawX = static_cast<std::int32_t>(
            static_cast<std::int64_t>(projectedX + 0.5));
        static_cast<void>(
            cg::render::DrawGraphic(drawX, drawY, 100, 0x3BE99, 0, &descriptor));
    }
    const bool mouseBelowLimit = (session.UiFrame().mouse.state->mouseY < platform::gWindowHeight - 24);
    if (!mouseBelowLimit
        || !((*reinterpret_cast<const unsigned char*>(
                    &session.UiFrame().mouse.state->valueD68DB4) < 212
                && ui::WindowItemDrag_ReadIndex(session) < 0)
            || session.WorldScene().movement.targetInputOverride != 0 || session.WorldScene().movement.targetInputAndDrawOverride != 0 || session.WorldScene().mapNotice.inputAndDrawOverride != 0)) {
        session.WorldScene().movement.leftHoldDurationMs = 0;
        session.WorldScene().movement.leftPressTick = 0;
        return static_cast<std::uint8_t>(mouseBelowLimit);
    }

    const auto leftClick = static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(session));
    if ((leftClick & 1u) != 0 && session.WorldScene().movement.leftButtonSuppressed == 0) {
        session.WorldScene().movement.targetLeftClick = 1;
        session.WorldScene().movement.leftHoldDurationMs = 0;
        session.WorldScene().movement.leftPressTick = platform::ReadTickCount64();
    }
    if ((static_cast<std::uint8_t>(platform::ReadSessionMouseHeldButtons(session)) & 1u) != 0
        && session.WorldScene().movement.leftButtonSuppressed == 0) {
        const std::uint64_t baseline = session.WorldScene().movement.leftPressTick;
        session.WorldScene().movement.targetLeftHeld = 1;
        if (baseline != 0) {
            const std::uint64_t now = platform::ReadTickCount64();
            session.WorldScene().movement.leftHoldDurationMs = now - session.WorldScene().movement.leftPressTick;
        }
    } else {
        session.WorldScene().movement.leftHoldDurationMs = 0;
        session.WorldScene().movement.leftPressTick = 0;
    }
    const auto rightClick = static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(session));
    if ((rightClick & 2u) != 0 && session.WorldScene().movement.targetInteractionClick == 0) {
        session.WorldScene().movement.targetInteractionClick = 1;
    }
    if ((static_cast<std::uint8_t>(platform::ReadSessionMouseHeldButtons(session)) & 2u) != 0
        && session.WorldScene().movement.targetInteractionClick == 0) {
        session.WorldScene().movement.targetRightHeld = 1;
    }
    return 2;
}

// 原函数：0x00455A90。
std::int32_t IsMapBattleSpectatingAllowed_455A90()
{
    return 1; // G05：取消地图观战白名单，调用方其余条件保持。
}

// 原函数：0x004FA8E0。
std::uintptr_t RequestEmoteWithResult_4FA8E0(session::ClientSession& session, const std::int32_t index)
{
    cg::yobi::YobiAction* const initialAction = session.WorldScene().player->action;
    if (initialAction == nullptr || session.WorldScene().sceneType == 10
        || session.WorldScene().movement.transitionRequestPending != 0 || session.WorldScene().movement.directionalTransitionPending != 0) {
        return reinterpret_cast<std::uintptr_t>(initialAction);
    }
    // 原401D00仅改AL，保留读取值高24位；只能读取一次，避免额外计数/RNG。
    const std::int32_t comparisonValue = static_cast<std::int32_t>(session.WorldScene().map.crypt->coordinateSyncPending);
    const std::uint32_t comparisonResult = (std::bit_cast<std::uint32_t>(comparisonValue) & 0xFFFFFF00u)
        | static_cast<std::uint32_t>(comparisonValue == 0);
    if (comparisonValue != 0 || index < 0) {
        return static_cast<std::uintptr_t>(comparisonResult);
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (session.WorldScene().movement.emoteRequestTick + 500u >= now) {
        return static_cast<std::uintptr_t>(now);
    }
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    bool useLimitedActions = cg::yobi::ReadMapActorAttachment44(action) != nullptr;
    if (!useLimitedActions) {
        const std::int32_t image = cg::yobi::GetYobiActionField2A8(action);
        useLimitedActions = !((image >= 0x186A0 && image <= 0x18A87)
            || (image >= 0x19A28 && image <= 0x1A130)
            || (image >= 0x1AF0E && image <= 0x1AF25)
            || (image >= 0x197D0 && image <= 0x19848)
            || (image >= 0x1D524 && image <= 0x1D553)
            || (image >= 0x1D55C && image <= 0x1D563));
    }
    std::int32_t selected = index;
    if (useLimitedActions
        && (selected == 0 || selected == 2 || selected == 4 || selected == 6
            || selected == 8 || selected == 10 || selected == 12 || selected == 14
            || selected == 16 || selected == 17)) {
        selected = 1;
    }
    const std::int32_t protocolAction = kEmoteProtocolActions584BB4[selected];
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(initialAction->ownerSession->Connection().SendWorldActionRequest(x, y, protocolAction));
    const std::int32_t localAction = kEmoteLocalActions584B6C[selected];
    SetPlayerAnimationState_51A060(session, localAction);
    const std::uint64_t completedAt = platform::ReadTickCount64();
    session.WorldScene().movement.emoteRequestTick = completedAt;
    return static_cast<std::uintptr_t>(completedAt);
}

// NFI01：邻格fIM生产，保两轴双读/F32桥/两tick和先Y后X；现发送普通空格，父主体保持。
// 原函数：0x0051B3E0。
std::uint32_t RequestAdjacentWorldInteraction_51B3E0(session::ClientSession& session)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    std::int32_t result = npcDialog.type;
    if (result != -1) {
        return std::bit_cast<std::uint32_t>(result);
    }
    const std::int32_t signX =
        (session.WorldScene().map.crypt->playerX - static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX));
    result = (session.WorldScene().map.crypt->playerX - static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX));
    if (signX < 0) {
        result = -result;
    }
    if (result > 1) {
        return std::bit_cast<std::uint32_t>(result);
    }
    const std::int32_t signY =
        (session.WorldScene().map.crypt->playerY - static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY));
    result = (session.WorldScene().map.crypt->playerY - static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY));
    if (signY < 0) {
        result = -result;
    }
    if (result > 1) {
        return std::bit_cast<std::uint32_t>(result);
    }
    const std::int32_t targetY = session.WorldScene().movement.cursorTargetY;
    const std::int32_t targetX = session.WorldScene().movement.cursorTargetX;
    result = HasWorldObjectAt_4450D0(session, targetX, targetY, 7);
    if (result == 0) {
        return 0;
    }
    const std::int32_t deltaX =
        (static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX) - session.WorldScene().map.crypt->playerX);
    const std::int32_t secondTargetY = session.WorldScene().movement.cursorTargetY;
    const float differenceX = static_cast<float>(deltaX);
    const std::int32_t deltaY =
        (static_cast<std::int32_t>(secondTargetY) - session.WorldScene().map.crypt->playerY);
    const float differenceY = static_cast<float>(deltaY);
    const std::int32_t direction = static_cast<std::int32_t>(
        GetEightWayMapDirection_46CDF0(differenceX, differenceY));
    const std::uint64_t now = platform::ReadTickCount64();
    if (session.WorldScene().lastAdjacentInteractionTick + 500u >= now) {
        return static_cast<std::uint32_t>(now);
    }
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(session.Connection().SendPositionDirectionInteraction(x, y, direction));
    const std::uint64_t sentAt = platform::ReadTickCount64();
    session.WorldScene().lastAdjacentInteractionTick = sentAt;
    return static_cast<std::uint32_t>(sentAt);
}

// 原函数：0x0046B370。
void TurnPlayerTowardCursorTarget_46B370(session::ClientSession& session)
{
    if (session.WorldScene().player->action == nullptr) {
        return;
    }
    const float movementX = std::bit_cast<float>(session.WorldScene().map.movementStepXBits);
    if (movementX < 0.0F || movementX > 0.0F) {
        return;
    }
    const float movementY = std::bit_cast<float>(session.WorldScene().map.movementStepYBits);
    if (movementY < 0.0F || movementY > 0.0F
        || session.WorldScene().movement.movementAndFacingBlocked != 0 || session.WorldScene().movement.inputBlocked != 0) {
        return;
    }
    if ((session.WorldScene().map.crypt->playerX == static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX))
        && (session.WorldScene().map.crypt->playerY == static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY))) {
        return;
    }
    const std::int32_t deltaX =
        (static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX) - session.WorldScene().map.crypt->playerX);
    const std::int32_t targetY = session.WorldScene().movement.cursorTargetY;
    const float differenceX = static_cast<float>(deltaX);
    const std::int32_t deltaY =
        (static_cast<std::int32_t>(targetY) - session.WorldScene().map.crypt->playerY);
    const float differenceY = static_cast<float>(deltaY);
    const std::int32_t direction = static_cast<std::int32_t>(
        GetEightWayMapDirection_46CDF0(differenceX, differenceY));
    const std::uint64_t now = platform::ReadTickCount64();
    if (session.WorldScene().lastCursorFacingRequestTick + 500u >= now) {
        return;
    }
    static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
    const std::uint32_t encoded = EncodeMovementDirectionByte_46BD20(direction, 1);
    const char text[2] {
        std::bit_cast<char>(static_cast<std::uint8_t>(encoded)), '\0',
    };
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(SendCurrentPlayerMovementPath_50C8D0(session, x, y, text));
    session.WorldScene().lastCursorFacingRequestTick = platform::ReadTickCount64();
}

// 原函数：0x00469C90。
std::uint8_t UpdateWorldMapInputAndMovement_469C90(session::ClientSession& session)
{
    const bool pendingIsZero =
        (session.WorldScene().map.crypt->coordinateSyncPending == 0);
    if (pendingIsZero && session.WorldScene().movement.transitionRequestPending == 0 && session.WorldScene().movement.directionalTransitionPending == 0) {
        session.WorldScene().movement.inputBlocked = 0;
    }
    if ((ReadPlayerActionFlagsByte(session) & 0x80u) != 0) {
        return static_cast<std::uint8_t>(pendingIsZero);
    }
    if (session.WorldScene().movement.targetInteractionClick != 0 && ui::WindowRuntime_ReadUiGate(session) == 0) {
        const std::int32_t targetY = session.WorldScene().movement.cursorTargetY;
        const std::int32_t targetX = session.WorldScene().movement.cursorTargetX;
        const std::int32_t objectIndex = FindWorldObjectAtWithActionFlags_445030(session, targetX, targetY, 8, 0x1000);
        if (objectIndex >= 0) {
            static_cast<void>(ui::WindowStallBrowse_RequestClose(session));
            static_cast<void>(ui::WindowOwnStall_RequestClose(session));
            static_cast<void>(session.Connection().RequestStallContents(objectIndex));
        }
        TurnPlayerTowardCursorTarget_46B370(session);
        static_cast<void>(RequestAdjacentWorldInteraction_51B3E0(session));
        const std::int32_t secondY = session.WorldScene().movement.cursorTargetY;
        const std::int32_t secondX = session.WorldScene().movement.cursorTargetX;
        const std::int32_t secondIndex = FindWorldObjectAt_445160(session, secondX, secondY, 8);
        if (secondIndex != -1) {
            static_cast<void>(session.Connection().RequestPlayerProfile(3, secondIndex));
        }
    }
    if ((session.WorldScene().partyActive == 0 || (ReadPlayerFlags18A(session) & 0x100u) != 0)
        && session.WorldScene().movement.movementAndFacingBlocked == 0 && session.WorldScene().movement.inputBlocked == 0 && ui::WindowRuntime_ReadUiGate(session) == 0) {
        const bool forceContinuousMove = session.WorldScene().movement.leftHoldDurationMs >= 500u;
        if (forceContinuousMove) {
            session.WorldScene().movement.continuousMovementActive = 1;
        }
        if (forceContinuousMove || session.WorldScene().movement.continuousMovementActive == 1) {
            const auto click = static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(session));
            if ((click & 1u) != 0) {
                session.WorldScene().movement.continuousMovementActive = 0;
            } else {
                const std::uint64_t now = platform::ReadTickCount64();
                if (session.WorldScene().movement.lastMoveTargetTick + 250u <= now) {
                    const std::uint64_t sampledTick = platform::ReadTickCount64();
                    const std::int32_t targetX = session.WorldScene().movement.cursorTargetX;
                    session.WorldScene().movement.lastMoveTargetTick = sampledTick;
                    session.WorldScene().map.crypt->moveTargetX = static_cast<std::int32_t>(targetX);
                    session.WorldScene().map.crypt->moveTargetY = static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY);
                    session.WorldScene().movement.pathRebuildPending = 1;
                }
                if ((static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX) - session.WorldScene().map.crypt->playerX) != 0
                    || (static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY) - session.WorldScene().map.crypt->playerY) != 0) {
                    const std::int32_t deltaY =
                        (static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY) - session.WorldScene().map.crypt->playerY);
                    const std::int32_t targetX = session.WorldScene().movement.cursorTargetX;
                    const float differenceY = static_cast<float>(deltaY);
                    const std::int32_t deltaX =
                        (static_cast<std::int32_t>(targetX) - session.WorldScene().map.crypt->playerX);
                    const float differenceX = static_cast<float>(deltaX);
                    const std::int32_t direction = static_cast<std::int32_t>(
                        GetEightWayMapDirection_46CDF0(differenceX, differenceY));
                    static_cast<void>(platform::RequestCursorState_506DE0(session, direction + 3, 0));
                }
            }
        } else if (session.WorldScene().movement.targetLeftClick != 0) {
            const std::uint64_t now = platform::ReadTickCount64();
            if (session.WorldScene().movement.lastMoveTargetTick + 250u <= now) {
                // 单次路径先发布tick，再采X；两个临时量的载荷写序也不同。
                session.WorldScene().movement.lastMoveTargetTick = platform::ReadTickCount64();
                session.WorldScene().map.crypt->moveTargetX = static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetX);
                session.WorldScene().map.crypt->moveTargetY = static_cast<std::int32_t>(session.WorldScene().movement.cursorTargetY);
                session.WorldScene().movement.pathRebuildPending = 1;
            }
        }
    }
    RebuildPartyFollowOrder_46A990(session);
    if (session.WorldScene().partyActive != 0 && (ReadPlayerFlags18A(session) & 0x100u) == 0) {
        return static_cast<std::uint8_t>(UpdatePartyFollowMovement_46A190(session));
    }
    return static_cast<std::uint8_t>(UpdatePlayerPathMovement_469FC0(session));
}

// 原函数：0x00469FC0。
std::uint16_t UpdatePlayerPathMovement_469FC0(session::ClientSession& session)
{
    const std::uint32_t stopped = session.WorldScene().map.waitingForRectangleData;
    session.WorldScene().map.partyCatchUpRateBits = 0x3F800000u;
    if (stopped != 0) {
        return static_cast<std::uint16_t>(stopped);
    }
    if ((session.WorldScene().map.crypt->coordinateSyncPending == 0)
        && session.WorldScene().movement.transitionRequestPending == 0 && session.WorldScene().movement.directionalTransitionPending == 0) {
        const std::int32_t pending = DispatchPendingPathEvent_46AB60(session);
        if (pending != 0) {
            return static_cast<std::uint16_t>(pending);
        }
        const double targetX = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotX) * 64.0;
        const std::uint32_t worldXBits = session.WorldScene().map.worldXBits;
        const float worldX = std::bit_cast<float>(worldXBits);
        if (!(targetX < worldX || targetX > worldX)) {
            const double targetY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotY) * 64.0;
            const std::uint32_t worldYBits = session.WorldScene().map.worldYBits;
            const float worldY = std::bit_cast<float>(worldYBits);
            if (!(targetY < worldY || targetY > worldY)) {
                if (session.WorldScene().movement.pathRebuildPending != 0 && session.WorldScene().movement.pendingDirectionCount == 0) {
                    session.WorldScene().movement.pathRebuildPending = 0;
                    static_cast<void>(BuildPlayerMovementPath_46B6F0(session));
                }
                // 原两次非零队列分支复用刚比较的W16，回调后才重新取样。
                const std::int16_t queuedCount = [&session]() -> std::int16_t {
                    std::int16_t pathCount = std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount);
                    if (pathCount == 0) {
                        const std::int16_t pendingCount =
                            std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount);
                        if (pendingCount != 0) {
                            return pendingCount;
                        }
                        TurnPlayerAndSendDirection_46B4B0(session, std::bit_cast<std::int16_t>(session.WorldScene().movement.finalFacingDirection));
                        pathCount = std::bit_cast<std::int16_t>(session.WorldScene().movement.pathCount);
                        session.WorldScene().movement.finalFacingDirection = 0xFFFFu;
                    }
                    if (pathCount > 0) {
                        const std::int16_t pendingCount =
                            std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount);
                        if (pendingCount != 0) {
                            return pendingCount;
                        }
                        QueueNextMovementDirections_46ABD0(session);
                        if (std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount) > 0) {
                            static_cast<void>(DetectPendingPathEvents_46AA00(session));
                        }
                        static_cast<void>(ui::WindowStallBrowse_RequestClose(session));
                        static_cast<void>(SendPendingMovementDirections_46AC10(session));
                    }
                    return std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirectionCount);
                }();
                if (queuedCount > 0) {
                    static_cast<void>(RequestMissingMapRectanglesAhead_46AF30(session));
                    const std::int16_t direction =
                        std::bit_cast<std::int16_t>(session.WorldScene().movement.pendingDirections[0]);
                    PopPendingMovementDirection_46BCF0(session);
                    const std::int32_t speed = session.WorldScene().player->walkSpeed;
                    const std::int16_t deltaY =
                        gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].y;
                    // 原401E00忽略实参高W16；复用单次读取的加法与S16扩展。
                    const std::int32_t nextY =
                        (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
                    const std::int16_t deltaX =
                        gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].x;
                    const std::int32_t nextX =
                        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
                    MovePlayerOneStep_46B1B0(session, nextX, nextY, speed);
                    const std::int32_t y =
                        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
                    const std::int32_t x =
                        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
                    AppendFirstFollowerPathPoint_46A5A0(session, x, y);
                }
            }
        }
    }
    AdvanceFollowersBehindPlayerLeader_46A5F0(session);
    const std::uint32_t stoppedAfterFollow = session.WorldScene().map.waitingForRectangleData;
    session.WorldScene().movement.reachedTarget = 0;
    if (stoppedAfterFollow != 0) {
        return static_cast<std::uint16_t>(stoppedAfterFollow);
    }
    AdvancePlayerWorldMovement_46A700(session);
    AdvancePlayerLeaderFollowers_46A940(session);
    const std::uint16_t result = UpdatePlayerMapWindow_468200(session);
    const std::uint32_t worldXBits = session.WorldScene().map.worldXBits;
    const std::uint32_t worldYBits = session.WorldScene().map.worldYBits;
    session.WorldScene().map.projectionReferenceXBits = worldXBits;
    session.WorldScene().map.projectionReferenceYBits = worldYBits;
    return result;
}

// 原函数：0x0046A410。
void SetPlayerMovementTarget_46A410(
    session::ClientSession& session,
    const std::int32_t x, const std::int32_t y, const std::int32_t speed)
{
    session.WorldScene().map.crypt->playerSnapshotX = static_cast<std::int32_t>(x);
    session.WorldScene().map.crypt->playerSnapshotY = static_cast<std::int32_t>(y);

    const std::int32_t pixelX =
        (session.WorldScene().map.crypt->playerSnapshotX * 64);
    const std::uint32_t worldXBits = session.WorldScene().map.worldXBits;
    const float differenceX = static_cast<float>(
        static_cast<double>(pixelX) - std::bit_cast<float>(worldXBits));
    const std::int32_t pixelY =
        (session.WorldScene().map.crypt->playerSnapshotY * 64);
    const std::uint32_t worldYBits = session.WorldScene().map.worldYBits;
    const platform::detail::MapMoveDifference difference {
        differenceX,
        static_cast<double>(pixelY) - std::bit_cast<float>(worldYBits),
    };
    platform::detail::MapMoveDirection direction;
    platform::detail::Cg2dMapMoveDirection(&difference, &direction);
    if (session.WorldScene().player->action != nullptr) {
        const double rate = speed;
        const float percent = 0.01F;
        session.WorldScene().map.movementStepXBits = std::bit_cast<std::uint32_t>(
            static_cast<float>(rate * direction.unroundedX * 4.0F * percent));
        session.WorldScene().map.movementStepYBits = std::bit_cast<std::uint32_t>(
            static_cast<float>(rate * direction.y * 4.0F * percent));
    } else {
        session.WorldScene().map.movementStepXBits = std::bit_cast<std::uint32_t>(
            static_cast<float>(direction.unroundedX * 4.0F));
        session.WorldScene().map.movementStepYBits = std::bit_cast<std::uint32_t>(
            static_cast<float>(direction.y * 4.0));
    }
    if (direction.unroundedX < 0.0 || direction.unroundedX > 0.0
        || direction.y < 0.0F || direction.y > 0.0F) {
        const auto value = static_cast<std::int32_t>(
            GetEightWayMapDirection_46CDF0(direction.x, direction.y));
        static_cast<void>(SetPlayerFacingDirection_51A040(session, value));
        static_cast<void>(MarkPlayerMovementActive_51A640(session));
    }
    SynchronizePlayerMapActionPosition_519EE0(session);
}

// 原函数：0x0046A700。
void AdvancePlayerWorldMovement_46A700(session::ClientSession& session)
{
    static_cast<void>(GetPlayerMapCoordinateSum_46CEC0(session));
    const float movementX = std::bit_cast<float>(session.WorldScene().map.movementStepXBits);
    bool idle = !(movementX < 0.0F || movementX > 0.0F);
    if (idle) {
        const float movementY = std::bit_cast<float>(session.WorldScene().map.movementStepYBits);
        idle = !(movementY < 0.0F || movementY > 0.0F);
    }
    if (idle) {
        if (ReadPlayerMovementActive_51A680(session) == 1) {
            SetPlayerAnimationState_51A060(session, 0);
            static_cast<void>(ClearPlayerMovementActive_51A660(session));
        }
        session.WorldScene().mapEffects.scene.value55DE98 = 0xFFFFu;
        static_cast<void>(StorePlayerMapCoordinateSum_46CEE0(session));
        SynchronizePlayerMapActionPosition_519EE0(session);
        return;
    }

    const float targetX = static_cast<float>(static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotX) * 64.0);
    const double scaledTargetY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotY) * 64.0;
    const std::uint32_t worldYBits = session.WorldScene().map.worldYBits;
    const float targetY = static_cast<float>(scaledTargetY);
    const float rateX = std::bit_cast<float>(session.WorldScene().map.partyCatchUpRateBits);
    const float rawStepX = std::bit_cast<float>(session.WorldScene().map.movementStepXBits);
    const double scaledX = static_cast<double>(rateX) * rawStepX;
    const std::uint32_t worldXBits = session.WorldScene().map.worldXBits;
    const float stepX = static_cast<float>(scaledX);
    const float rateY = std::bit_cast<float>(session.WorldScene().map.partyCatchUpRateBits);
    const float rawStepY = std::bit_cast<float>(session.WorldScene().map.movementStepYBits);
    const float stepY = static_cast<float>(static_cast<double>(rateY) * rawStepY);
    const double distance = GetSquaredWorldDistance_46FB80(
        std::bit_cast<float>(worldXBits), std::bit_cast<float>(worldYBits),
        targetX, targetY);
    const double squaredY = static_cast<double>(stepY) * stepY;
    const double squaredX = static_cast<double>(stepX) * stepX;
    const double squaredStep = squaredY + squaredX;
    if (!(squaredStep >= distance)) {
        const std::uint32_t currentXBits = session.WorldScene().map.worldXBits;
        session.WorldScene().map.worldXBits = std::bit_cast<std::uint32_t>(static_cast<float>(
            static_cast<double>(std::bit_cast<float>(currentXBits)) + stepX));
        const std::uint32_t currentYBits = session.WorldScene().map.worldYBits;
        session.WorldScene().map.worldYBits = std::bit_cast<std::uint32_t>(static_cast<float>(
            static_cast<double>(std::bit_cast<float>(currentYBits)) + stepY));
    } else {
        // 原先计算X格值，但先发布世界坐标/移动槽/C8222E，再截断并构造临时量。
        const double gridX = targetX * 0.015625;
        session.WorldScene().map.worldXBits = std::bit_cast<std::uint32_t>(targetX);
        session.WorldScene().map.worldYBits = std::bit_cast<std::uint32_t>(targetY);
        session.WorldScene().map.movementStepXBits = 0;
        session.WorldScene().map.movementStepYBits = 0;
        session.WorldScene().movement.reachedTarget = 1;
        const auto x = static_cast<std::int32_t>(static_cast<std::int64_t>(gridX));
        session.WorldScene().map.crypt->playerX = static_cast<std::int32_t>(x);

        const std::uint32_t currentYBits = session.WorldScene().map.worldYBits;
        const auto y = static_cast<std::int32_t>(static_cast<std::int64_t>(
            std::bit_cast<float>(currentYBits) * 0.015625));
        session.WorldScene().map.crypt->playerY = static_cast<std::int32_t>(y);

        const std::int32_t count = session.WorldScene().player->value174;
        if (count > 0) {
            const std::int32_t remaining = count - 1;
            session.WorldScene().player->value174 = remaining;
            if (remaining <= 0) {
                cg::yobi::YobiAction* const action = session.WorldScene().player->action;
                if (action != nullptr) {
                    cg::yobi::BeginMapActorPhase2(action);
                    cg::script::ResetAutoBattleActionRecord(session);
                    const std::int32_t snapshotY =
                        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotY);
                    const std::int32_t snapshotX =
                        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotX);
                    static_cast<void>(session.Connection().SendWorldActionRequest(snapshotX, snapshotY, 70));
                }
            }
        }
    }
    SetPlayerAnimationState_51A060(session, 1);
    static_cast<void>(MarkPlayerMovementActive_51A640(session));
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    if (action != nullptr) {
        session.WorldScene().mapEffects.scene.value55DE98 =
            cg::yobi::ReadYobiDirectionLow16(action);
    }
    static_cast<void>(StorePlayerMapCoordinateSum_46CEE0(session));
    SynchronizePlayerMapActionPosition_519EE0(session);
}

// 原函数：0x00519A80。
void CreatePlayerMapPresence_519A80(session::ClientSession& session)
{
    const std::int32_t direction = session.WorldScene().player->direction;
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    CreateOrUpdatePlayerMapActor_519CD0(session, session.WorldScene().player->imageNo, x, y, direction);
    const auto flags = static_cast<std::uint8_t>(session.WorldScene().player->flags18A);
    const std::int32_t flag40 = (flags & 0x40u) != 0;
    const std::int32_t flag80 = (flags & 0x80u) != 0;

    std::array<std::wstring, 4> titles;
    cg::core::NullSub_509080();
    titles[0] = session.WorldScene().player->ownTitle;
    cg::core::NullSub_509080();
    titles[1] = session.WorldScene().player->text12A;
    cg::core::NullSub_509080();
    titles[2] = session.WorldScene().player->text14B;
    const std::int32_t value188 =
        std::bit_cast<std::int16_t>(session.WorldScene().player->value188);
    const std::int32_t level = session.WorldScene().player->level;
    SetPlayerMapIdentity_51A090(session,
        session.WorldScene().player->name.data(), titles, level, value188, flag40, flag80);

    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    if (action != nullptr) {
        cg::yobi::CopyYobiPlayerHp(action, &session.WorldScene().player->hp);
        cg::yobi::CopyYobiPlayerMaxHp(
            session.WorldScene().player->action, &session.WorldScene().player->maxHp);
        const std::uint32_t objectIndex = session.WorldScene().player->objectIndex;
        for (auto& slot : session.WorldScene().petMapSlots) {
            if (slot.flags != 0 && slot.objectIndex == objectIndex) {
                slot.action = session.WorldScene().player->action;
                break;
            }
        }
    }
}

// 原函数：0x0051A090。
cg::yobi::YobiAction* SetPlayerMapIdentity_51A090(
    session::ClientSession& session,
    const std::wstring_view name, const std::array<std::wstring, 4>& titles, const std::int32_t level,
    const std::int32_t value188, const std::int32_t flag40,
    const std::int32_t flag80)
{
    const auto nameLength = static_cast<std::int32_t>(cg::text::ToGbk(name).size());
    if (nameLength <= 16) {
        // 519A80 的源就是本槽；原 rep movs 允许同源复制。
        session.WorldScene().player->name = name;
    }

    cg::core::NullSub_509080();
    if (cg::text::ToGbk(titles[0]).size() <= 16) {
        session.WorldScene().player->ownTitle = titles[0];
    }
    cg::core::NullSub_509080();
    if (cg::text::ToGbk(titles[1]).size() <= 32) {
        session.WorldScene().player->text12A = titles[1];
    }
    cg::core::NullSub_509080();
    if (cg::text::ToGbk(titles[2]).size() <= 32) {
        session.WorldScene().player->text14B = titles[2];
    }
    cg::core::NullSub_509080();
    if (cg::text::ToGbk(titles[3]).size() <= 16) {
        session.WorldScene().player->text15BB8 = titles[3];
    }
    session.WorldScene().player->level = level;
    session.WorldScene().player->value188 = static_cast<std::uint16_t>(value188);
    if (flag40 != 0) {
        session.WorldScene().player->flags18A |= 0x40u;
    }
    if (flag80 != 0) {
        session.WorldScene().player->flags18A |= 0x80u;
    }
    return cg::yobi::PublishPlayerActionIdentity(session,
        name, titles, nameLength, level, value188);
}

// 原函数：0x0051A4B0。
void CopyPlayerIdentityToMapAction_51A4B0(session::ClientSession& session)
{
    cg::yobi::CopyInitialPlayerActionIdentity(session,
        session.WorldScene().player->name.data(), session.WorldScene().player->ownTitle.data(),
        &session.WorldScene().player->level, &session.WorldScene().player->hp, &session.WorldScene().player->maxHp);
}

// 原函数：0x00519CD0。
void CreateOrUpdatePlayerMapActor_519CD0(
    session::ClientSession& session, const std::int32_t imageNo, const std::int32_t x, const std::int32_t y,
    const std::int32_t direction)
{
    cg::yobi::YobiAction* const oldAction = session.WorldScene().player->action;
    session.WorldScene().player->imageNo = imageNo;
    session.WorldScene().player->direction = direction;
    if (oldAction != nullptr) {
        SetPlayerMapAppearance_519E50(session, imageNo, direction);
        static_cast<void>(SetPlayerMapCoordinates_519EC0(session, x, y));
        SynchronizePlayerMapActionPosition_519EE0(session);
        return;
    }

    cg::yobi::YobiAction* const action =
        cg::yobi::CreateMapActorAction_441DB0(session, imageNo, x, y, direction);
    session.WorldScene().player->action = action;
    if (action != nullptr) {
        cg::yobi::SetYobiPlayerFlag(action);
        cg::yobi::YobiAction* const current = session.WorldScene().player->action;
        cg::yobi::SetYobiWalkSpeed(current, session.WorldScene().player->walkSpeed);
    }
}

// 原函数：0x00519E50。
void SetPlayerMapAppearance_519E50(session::ClientSession& session, const std::int32_t imageNo, const std::int32_t direction)
{
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    session.WorldScene().player->imageNo = imageNo;
    session.WorldScene().player->direction = direction;
    if (action == nullptr) {
        return;
    }
    cg::yobi::SetYobiActionField2A8(action, imageNo);
    cg::yobi::SetYobiActionField2B8(session.WorldScene().player->action, direction);
    cg::yobi::YobiAction* const current = session.WorldScene().player->action;
    if (cg::yobi::ReadMapActorAttachment44(current) != nullptr) {
        const std::int32_t mapped =
            ResolveRidingCharacterImage_51C0D0(cg::yobi::GetYobiActionField2A8(current));
        cg::yobi::SetYobiActionField2A8(session.WorldScene().player->action, mapped);
    }
}

// 原函数：0x0051A040。
std::int32_t SetPlayerFacingDirection_51A040(session::ClientSession& session, const std::int32_t direction)
{
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    session.WorldScene().player->direction = direction;
    if (action != nullptr) {
        cg::yobi::SetYobiActionField2B8(action, direction);
    }
    return direction;
}

// 原函数：0x0051A060。
void SetPlayerAnimationState_51A060(session::ClientSession& session, const std::int32_t characterAction)
{
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    if (action != nullptr) {
        cg::yobi::SetMapActorAnimationState_43EFC0(
            action, characterAction, characterAction == 1 ? 0 : 1);
    }
}

// 原函数：0x0051A840。
void ApplyPlayerActionCommand_51A840(
    session::ClientSession& session,
    const std::int32_t x, const std::int32_t y, const std::int32_t direction,
    const std::int32_t characterAction, const std::int32_t option1,
    const std::int32_t option2, const std::int32_t option3, const std::int32_t option4)
{
    switch (characterAction) {
    case 0: case 2: case 3: case 4: case 6: case 17: case 18: case 19:
        SetPlayerAnimationState_51A060(session, characterAction);
        return;
    case 1: {
        const std::int32_t speed = option1 == -1 ? 100 : option1;
        cg::yobi::YobiAction* const action = session.WorldScene().player->action;
        session.WorldScene().player->walkSpeed = speed;
        cg::yobi::SetYobiWalkSpeed(action, speed);
        SetPlayerAnimationState_51A060(session, 1);
        return;
    }
    case 5: case 7: case 8: case 9: case 10: case 11:
    case 12: case 13: case 14: case 15: case 16:
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        SetPlayerAnimationState_51A060(session, characterAction);
        return;
    case 30: case 31:
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        SetPlayerAnimationState_51A060(session, characterAction == 30 ? 1 : 0);
        return;
    case 40: case 41: case 42: case 44:
        static_cast<void>(SetPlayerMapCoordinates_519EC0(session, x, y));
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        static_cast<void>(RestorePlayerMovementSnapshot_4681B0(session));
        if (characterAction == 41) {
            if (option1 == 1) {
                MarkPlayerAsPartyLeader_51A5A0(session);
            } else {
                static_cast<void>(ClearPlayerLeaderMarker_51A5B0(session));
            }
        } else if (characterAction == 42) {
            if (option1 == 1) {
                Sub_51A600(session);
            } else {
                Sub_51A610(session);
            }
        } else if (characterAction == 44) {
            if (option1 == 1) {
                Sub_51A620(session);
            } else {
                Sub_51A630(session);
            }
        }
        return;
    case 45:
        if (option1 == 1) {
            ShowPlayerPersistentStatusIcon_51BDB0(session);
        } else {
            HidePlayerPersistentStatusIcon_51BDC0(session);
        }
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 46:
        if (option1 != 0) {
            static_cast<void>(SetPlayerStatusIcon_51BDD0(session, option1));
        } else {
            ClearPlayerStatusIcon_51BDF0(session);
        }
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 47:
        ShowPlayerTimedStatusIcon_51BE10(session);
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 48:
        if (option1 == 1) {
            ShowPlayerPetPersistentStatusIcon_51BE20(session);
        } else {
            HidePlayerPetPersistentStatusIcon_51BE30(session);
        }
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 49:
        ShowPlayerPetTimedStatusIcon_51BE40(session);
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 50:
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 51:
        if (IsMapCellBlocked_469810(session, x, y) == 0) {
            static_cast<void>(SetPlayerMapCoordinates_519EC0(session, x, y));
        }
        SynchronizePlayerMapActionPosition_519EE0(session);
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        SetPlayerAnimationState_51A060(session, 0);
        static_cast<void>(RestorePlayerMovementSnapshot_4681B0(session));
        return;
    case 60:
        cg::yobi::ApplyPlayerAppearanceReply(session,
            option1, option2, option3, option4, &session.WorldScene().player->imageNo);
        return;
    case 63:
        static_cast<void>(SetPlayerStatusIcon_51BDD0(session, option1));
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 64:
        ClearPlayerStatusIcon_51BDF0(session);
        static_cast<void>(SetPlayerFacingDirection_51A040(session, direction));
        return;
    case 70:
        cg::yobi::ApplyPlayerRideReply(session, option1, option2, &session.WorldScene().player->value174);
        return;
    case 80:
        cg::yobi::ApplyPlayerPhase3Reply(session, option1);
        return;
    case 200:
        if (option1 != 0) {
            reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[3] |= 0x10u;
        } else {
            auto* const actionBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C) + 2;
            std::uint16_t actionFlags;
            std::memcpy(&actionFlags, actionBytes, sizeof(actionFlags));
            actionFlags &= 0xEFFFu;
            std::memcpy(actionBytes, &actionFlags, sizeof(actionFlags));
        }
        return;
    default:
        return;
    }
}

// 原函数：0x00519D50。
std::int8_t DestroyPlayerMapPresence_519D50(session::ClientSession& session)
{
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    if (action != nullptr) {
        cg::yobi::ClearMapActorAttachments(action);
        cg::yobi::MarkDeath(session.WorldScene().player->action);
        session.WorldScene().player->action = nullptr;
    }
    ClearPlayerLeaderMarker_51A5B0(session);
    if (GetPlayerStatusIcon_51BEC0(session) == 0) {
        return 0;
    }
    return RequestPlayerStatusIcon_51BE50(session, 0);
}

// 原函数：0x0051A5A0。
void MarkPlayerAsPartyLeader_51A5A0(session::ClientSession& session)
{
    auto* const flagBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18A);
    flagBytes[1] |= 1u;
    *reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C) = 1u;
}

// 原函数：0x0051A5E0。
void MarkPlayerAsPartyMember_51A5E0(session::ClientSession& session)
{
    auto* const flagBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18A);
    flagBytes[1] |= 2u;
}

// 原函数：0x0051A5F0。
void ClearPlayerPartyMembership_51A5F0(session::ClientSession& session)
{
    session.WorldScene().player->flags18A &= 0xFDFFu;
}

// 原函数：0x0051A600。
void Sub_51A600(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18A)[1] |= 0x40u;
}

// 原函数：0x0051A610。
void Sub_51A610(session::ClientSession& session)
{
    session.WorldScene().player->flags18A &= 0xBFFFu;
}

// 原函数：0x0051A620。
void Sub_51A620(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18A)[1] |= 0x80u;
}

// 原函数：0x0051A630。
void Sub_51A630(session::ClientSession& session)
{
    session.WorldScene().player->flags18A &= 0x7FFFu;
}

// 原函数：0x0051BDB0。
void ShowPlayerPersistentStatusIcon_51BDB0(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[2] |= 1u;
}

// 原函数：0x0051BDC0。
void HidePlayerPersistentStatusIcon_51BDC0(session::ClientSession& session)
{
    auto* const actionBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C) + 2;
    std::uint16_t actionFlags;
    std::memcpy(&actionFlags, actionBytes, sizeof(actionFlags));
    actionFlags &= 0xFFFEu;
    std::memcpy(actionBytes, &actionFlags, sizeof(actionFlags));
}

// 原函数：0x0051BE10。
void ShowPlayerTimedStatusIcon_51BE10(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[2] |= 0x24u;
}

// 原函数：0x0051BE20。
void ShowPlayerPetPersistentStatusIcon_51BE20(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[2] |= 8u;
}

// 原函数：0x0051BE30。
void HidePlayerPetPersistentStatusIcon_51BE30(session::ClientSession& session)
{
    auto* const actionBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C) + 2;
    std::uint16_t actionFlags;
    std::memcpy(&actionFlags, actionBytes, sizeof(actionFlags));
    actionFlags &= 0xFFF7u;
    std::memcpy(actionBytes, &actionFlags, sizeof(actionFlags));
}

// 原函数：0x0051BE40。
void ShowPlayerPetTimedStatusIcon_51BE40(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[2] |= 0x50u;
}

// 原函数：0x0051A5B0。
cg::yobi::YobiAction* ClearPlayerLeaderMarker_51A5B0(session::ClientSession& session)
{
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    *reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C) = 0;
    if (action == nullptr || cg::yobi::GetYobiActionField2E4(action) != cg::yobi::OverheadMarkerMode_CustomImageKeepMarkerFlag) {
        session.WorldScene().player->flags18A &= 0xFEFFu;
    }
    return action;
}

// 原函数：0x0051BDD0。
std::int32_t SetPlayerStatusIcon_51BDD0(session::ClientSession& session, const std::int32_t value)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[2] |= 2u;
    session.WorldScene().player->value190 = value;
    return value;
}

// 原函数：0x0051BDF0。
void ClearPlayerStatusIcon_51BDF0(session::ClientSession& session)
{
    auto* const actionBytes = reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C) + 2;
    std::uint16_t actionFlags;
    std::memcpy(&actionFlags, actionBytes, sizeof(actionFlags));
    actionFlags &= 0xFFFDu;
    std::memcpy(actionBytes, &actionFlags, sizeof(actionFlags));
    session.WorldScene().player->value190 = 0;
}

} // namespace detail

namespace detail {

// 原 [5199A0,519A7E)：六块清零后恢复设置与编号，不重建CryptInt。
void InitializePlayerRuntimeState_5199A0(network::CgConnection& connection)
{
    static_assert(sizeof(connection.Owner().WorldScene().petPairs) == 0x28);

    // 玩家／宠物的宽物品与CryptInt按类型清理，其余原字节存储保持整块清零。
    connection.Owner().WorldScene().player->ClearRaw(connection.Owner().WorldScene().playerItems);
    for (PetRuntimeRecord& record : (*connection.Owner().WorldScene().petRecords)) {
        record.ClearRaw();
    }
    connection.Owner().WorldScene().petMapSlots.fill({});
    connection.Owner().WorldScene().playerSkills.jobName.clear();
    for (auto& skill : connection.Owner().WorldScene().playerSkills.skills) skill = {};
    connection.Owner().WorldScene().playerSkills.pairs = {};
    connection.Owner().WorldScene().playerSkills.valueF633E8 = 0;
    connection.Owner().WorldScene().mail.data->contacts.fill({});
    std::memset(connection.Owner().WorldScene().petPairs.data(), 0, sizeof(connection.Owner().WorldScene().petPairs));

    const volatile std::int16_t& selected = connection.LoginRequests().selectedCharacterIndex;
    const std::int16_t unusedSelected = selected;
    static_cast<void>(unusedSelected);
    cg::core::NullSub_509080();
    static_cast<void>(login::detail::RestoreCharacterDisplaySettings_520550(connection.Owner(), selected));
    static_cast<void>(login::detail::RestoreCharacterBgmTarget_520770(connection.Owner(), selected));

    connection.Owner().WorldScene().partyActive = 0;
    for (PetMapCharaSlot& slot : connection.Owner().WorldScene().petMapSlots) {
        slot.flags = 0;
        slot.objectIndex = 0;
        slot.action = nullptr;
    }

    const std::int32_t selectedGraphic = connection.CharacterSelectUi().selectedGraphicNo;
    const std::int32_t value = connection.Owner().WorldScene().initialDuelPoints;
    connection.Owner().WorldScene().player->value17C = selectedGraphic;
    connection.Owner().WorldScene().player->value104 = value;
    for (TitleRecord& title : connection.Owner().WorldScene().playerTitles) {
        title.id = -1;
    }
    for (std::int32_t index = 0; index < kSkillSlotCount; ++index) {
        ResetSkillRecipeSlots_519950(connection.Owner(), index);
    }
    connection.Owner().WorldScene().player->direction = -1;
}

// 原 [0x455BD0,0x455C56)：GVC01清理无消费者槽，保留有效状态重置顺序及返回零。
std::int32_t InitializeWorldSceneFlags_455BD0(session::ClientSession& session)
{
    session.WorldScene().movement.movementAndFacingBlocked = 0;
    session.WorldScene().mapNotice.startTick = 0;
    session.WorldScene().movement.targetInputAndDrawOverride = 0;
    return 0;
}

// 原 [0x504A30,0x504A43)：先加载记录，弃返回，再清两槽并返回完整零。
std::int32_t InitializeGameplayNotifications_504A30(session::ClientSession& session)
{
    LoadChatInputHistory_44A090(session);
    session.WorldScene().unspentAttributePoints = 0;
    session.WorldScene().battleResult.pendingMode = 0;
    return 0;
}

// 原 [0x43C8F0,0x43C90A)；按序写四个独立 S32 槽并返回完整 -1。
std::int32_t ResetBattleCommandSelection_43C8F0(session::ClientSession& session)
{
    session.WorldScene().battle.firstActionSelectionMode = 0;
    session.WorldScene().battle.secondActionSelectionMode = 0;
    session.WorldScene().battle.lastCommandPetIndex = -1;
    session.WorldScene().battle.selectedPetTechniqueIndex = -1;
    return -1;
}

// 原 [0x504100,0x504113)；LWR03移除旧选择备份CAFEA0，其余两槽清理及返回0保持。
std::int32_t ResetSceneUiState_504100(session::ClientSession& session)
{
    session.WorldScene().unspentAttributePoints = 0;
    session.WorldScene().battleResult.pendingMode = 0;
    return 0;
}

// 原函数：0x0045EEE0。
std::int32_t ProcessLogoutTransition_45EEE0(session::ClientSession& session)
{
    auto& logout = session.WorldScene().logout;
    const std::uint32_t phase = logout.transitionPhase;
    if (phase == 1) {
        if (ProcessSceneTransitionEffect_51FDE0(session, 14, 8, 0x40000000U) == 1) {
            session.WorldScene().frameBackgroundMode = 0;
            render::SelectSessionPalette(session, 0, 0);
            return 1;
        }
    } else if (phase == 0) {
        CaptureSceneAndSelectEvenVariant_51D750(session);
        session.WorldScene().frameBackgroundMode = 2;
        cg::audio::BeginBgmFadeOut_52B990(session);
        const std::uint64_t tick = platform::ReadTickCount64();
        const std::uint32_t next = logout.transitionPhase + 1;
        BeginSceneTransition(session);
        logout.transitionPhase = next;
        if (cg::session::GetClientHost().CurrentSession() == &session) {
            platform::gLastRenderDt = static_cast<double>(tick);
        }
        ui::WindowRuntime_ProcessScene(session);
        cg::yobi::ClearObservationGroups_43F230(session);
    }
    return 0;
}

// 原[51D790,51E0A0)：完整九模式；FST后仍参与计算的值保留PC53中间精度。
std::int32_t ProcessSceneSlideOut_51D790(
    session::ClientSession& session, const std::int32_t mode, const std::int32_t value, const std::uint32_t payloadBits,
    const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& slide = session.WorldScene().slideTransition;
    auto& gTransitionXFF48E8 = slide.x;
    auto& gTransitionAlternateXFF48EC = slide.alternateX;
    auto& gTransitionYFF48F0 = slide.y;
    auto& gTransitionAlternateYFF48F4 = slide.alternateY;
    auto& gTransitionVelocityFF48F8 = slide.velocity;
    auto& gTransitionActiveLinesFF48FC = slide.activeLines;
    auto& gTransitionLines = slide.lines;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
    } else {
        const std::uint32_t trigger = gSceneTransitionResetPending_58B6D0;
        std::int32_t completed = 0;
        std::array<std::int32_t, 4> rectangle {0, 0, 640, 480};
        if (trigger == 1) {
            completed = -1;
            gSceneTransitionResetPending_58B6D0 = 0;
            gTransitionXFF48E8 = 0.0f;
            gTransitionAlternateXFF48EC = 0.0f;
            gTransitionYFF48F0 = 0.0f;
            gTransitionVelocityFF48F8 = 0.0f;
        }
        const float acceleration = std::bit_cast<float>(payloadBits);
        const std::int8_t step = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
        constexpr float defaultX = 0.4F;
        constexpr float defaultY = 0.3F;
        // 原FCOMP的C3选择默认值；零及unordered均走默认。
        const bool customAcceleration = acceleration < 0.0f || acceleration > 0.0f;
        auto& speeds = gTransitionLines.speed;
        auto& offsetsX = gTransitionLines.x;
        auto& offsetsY = gTransitionLines.y;
        switch (mode) {
        case 0: {
            const double position = static_cast<double>(gTransitionYFF48F0)
                - gTransitionVelocityFF48F8;
            gTransitionYFF48F0 = static_cast<float>(position);
            gTransitionVelocityFF48F8 = static_cast<float>(
                static_cast<double>(gTransitionVelocityFF48F8)
                + (customAcceleration ? acceleration : defaultY));
            if (!(position > -480.0f)) {
                completed = 1;
            }
            break;
        }
        case 1:
        case 5: {
            const double position = static_cast<double>(gTransitionVelocityFF48F8)
                + gTransitionYFF48F0;
            gTransitionYFF48F0 = static_cast<float>(position);
            if (mode == 5) {
                gTransitionAlternateYFF48F4 = static_cast<float>(
                    static_cast<double>(gTransitionAlternateYFF48F4)
                    - gTransitionVelocityFF48F8);
            }
            gTransitionVelocityFF48F8 = static_cast<float>(
                static_cast<double>(gTransitionVelocityFF48F8)
                + (customAcceleration ? acceleration : defaultY));
            if (position >= 480.0f) {
                completed = 1;
            }
            break;
        }
        case 2: {
            const double position = static_cast<double>(gTransitionXFF48E8)
                - gTransitionVelocityFF48F8;
            gTransitionXFF48E8 = static_cast<float>(position);
            gTransitionVelocityFF48F8 = static_cast<float>(
                static_cast<double>(gTransitionVelocityFF48F8)
                + (customAcceleration ? acceleration : defaultX));
            if (!(position > -640.0f)) {
                completed = 1;
            }
            break;
        }
        case 3:
        case 4: {
            const double position = static_cast<double>(gTransitionVelocityFF48F8)
                + gTransitionXFF48E8;
            gTransitionXFF48E8 = static_cast<float>(position);
            if (mode == 4) {
                gTransitionAlternateXFF48EC = static_cast<float>(
                    static_cast<double>(gTransitionAlternateXFF48EC)
                    - gTransitionVelocityFF48F8);
            }
            gTransitionVelocityFF48F8 = static_cast<float>(
                static_cast<double>(gTransitionVelocityFF48F8)
                + (customAcceleration ? acceleration : defaultX));
            if (position >= 640.0f) {
                completed = 1;
            }
            break;
        }
        case 6: {
            double active;
            if (completed == -1) {
                std::fill_n(speeds.begin(), 480, 0.0f);
                std::fill_n(offsetsX.begin(), 480, 0.0f);
                gTransitionVelocityFF48F8 = customAcceleration ? acceleration : 1.0f;
                completed = 0;
                active = 0.0;
            } else {
                active = gTransitionActiveLinesFF48FC;
            }
            for (std::int32_t index = 0; index < active; ++index) {
                if ((index & 1) != 0) {
                    const double speed = static_cast<double>(gTransitionVelocityFF48F8)
                        + speeds[index];
                    speeds[index] = static_cast<float>(speed);
                    offsetsX[index] = static_cast<float>(speed + offsetsX[index]);
                    const std::int32_t reverse = 480 - index;
                    const double reverseSpeed = static_cast<double>(gTransitionVelocityFF48F8)
                        + speeds[reverse];
                    speeds[reverse] = static_cast<float>(reverseSpeed);
                    offsetsX[reverse] = static_cast<float>(
                        reverseSpeed + offsetsX[reverse]);
                } else {
                    const double speed = static_cast<double>(speeds[index])
                        - gTransitionVelocityFF48F8;
                    speeds[index] = static_cast<float>(speed);
                    offsetsX[index] = static_cast<float>(speed + offsetsX[index]);
                    const std::int32_t reverse = 478 - index;
                    const double reverseSpeed = static_cast<double>(speeds[reverse])
                        - gTransitionVelocityFF48F8;
                    speeds[reverse] = static_cast<float>(reverseSpeed);
                    offsetsX[reverse] = static_cast<float>(
                        reverseSpeed + offsetsX[reverse]);
                }
            }
            gTransitionActiveLinesFF48FC = static_cast<float>(
                active + (step != 0 ? step : 4.0));
            if (gTransitionActiveLinesFF48FC > 241.0f) {
                gTransitionActiveLinesFF48FC = 241.0f;
            }
            if (!(offsetsX[241] >= -640.0f)) {
                completed = 1;
            }
            if (offsetsX[241] > 640.0f) {
                completed = 1;
            }
            break;
        }
        case 7:
        case 8: {
            double active;
            if (completed == -1) {
                std::fill_n(speeds.begin(), 480, 0.0f);
                for (std::int32_t index = 0; index < 480; ++index) {
                    offsetsY[index] = static_cast<float>(index);
                }
                gTransitionVelocityFF48F8 = customAcceleration ? acceleration : 1.0f;
                completed = 0;
                active = 0.0;
            } else {
                active = gTransitionActiveLinesFF48FC;
            }
            if (mode == 7) {
                for (std::int32_t index = 0; index < active; ++index) {
                    const std::int32_t reverse = 480 - index;
                    if (reverse >= 240) {
                        const double speed = static_cast<double>(speeds[index])
                            - gTransitionVelocityFF48F8;
                        speeds[index] = static_cast<float>(speed);
                        offsetsY[index] = static_cast<float>(
                            speed + offsetsY[index]);
                        if (reverse > 240) {
                            const double reverseSpeed = static_cast<double>(gTransitionVelocityFF48F8)
                                + speeds[reverse];
                            speeds[reverse] = static_cast<float>(reverseSpeed);
                            offsetsY[reverse] = static_cast<float>(
                                reverseSpeed + offsetsY[reverse]);
                        }
                    }
                }
                gTransitionActiveLinesFF48FC = static_cast<float>(
                    active + (step != 0 ? step : 4.0));
                if (gTransitionActiveLinesFF48FC > 241.0f) {
                    gTransitionActiveLinesFF48FC = 241.0f;
                }
                if (!(offsetsY[241] >= -640.0f)) {
                    completed = 1;
                }
                if (offsetsY[241] > 640.0f) {
                    completed = 1;
                }
            } else {
                for (std::int32_t index = 0; index < active; ++index) {
                    const float speed = static_cast<float>(
                        static_cast<double>(gTransitionVelocityFF48F8)
                        + speeds[index]);
                    speeds[index] = speed;
                    // 原局部F32重读，不复用上方未舍入的和。
                    if (!(speed >= 100.0f)) {
                        offsetsY[index] = static_cast<float>(
                            static_cast<double>(speed) + offsetsY[index]);
                    } else {
                        offsetsY[index] = static_cast<float>(
                            offsetsY[index] + 100.0);
                    }
                }
                gTransitionActiveLinesFF48FC = static_cast<float>(
                    active + (step != 0 ? step : 16.0));
                if (gTransitionActiveLinesFF48FC > 480.0f) {
                    gTransitionActiveLinesFF48FC = 480.0f;
                }
                if (offsetsY[479] > 600.0f) {
                    completed = 1;
                }
            }
            break;
        }
        default:
            break;
        }

        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        switch (mode) {
        case 4:
            for (std::int32_t row = 0; row < 480; ++row) {
                render::TextureSurface* const source = render::gCpuTempSurface;
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                const std::int32_t x = TruncateTransitionCoordinate(
                    (row & 1) != 0 ? gTransitionXFF48E8 : gTransitionAlternateXFF48EC);
                static_cast<void>(DrawTransitionRectangle(
                    static_cast<std::int16_t>(x), static_cast<std::int16_t>(row), rectangle, source));
            }
            break;
        case 5:
            for (std::int32_t row = 0; row < 480; ++row) {
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                render::TextureSurface* const source = render::gCpuTempSurface;
                const std::int32_t y = TruncateTransitionCoordinate(
                    (row & 1) != 0 ? gTransitionYFF48F0 : gTransitionAlternateYFF48F4);
                static_cast<void>(DrawTransitionRectangle(
                    0, static_cast<std::int16_t>(row + y), rectangle, source));
            }
            break;
        case 6:
            for (std::int32_t row = 0; row < 480; ++row) {
                render::TextureSurface* const source = render::gCpuTempSurface;
                const double position = offsetsX[row];
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                const std::int32_t x = TruncateTransitionCoordinate(position);
                static_cast<void>(DrawTransitionRectangle(
                    static_cast<std::int16_t>(x), static_cast<std::int16_t>(row), rectangle, source));
            }
            break;
        case 7:
        case 8:
            for (std::int32_t row = 479; row > 0; --row) {
                render::TextureSurface* const source = render::gCpuTempSurface;
                const double position = offsetsY[row];
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                const std::int32_t y = TruncateTransitionCoordinate(position);
                static_cast<void>(DrawTransitionRectangle(
                    0, static_cast<std::int16_t>(y), rectangle, source));
            }
            break;
        default: {
            render::TextureSurface* const source = render::gCpuTempSurface;
            const std::int32_t y = TruncateTransitionCoordinate(gTransitionYFF48F0);
            const std::int32_t x = TruncateTransitionCoordinate(gTransitionXFF48E8);
            static_cast<void>(DrawTransitionRectangle(
                static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), rectangle, source));
            break;
        }
        }
        if (completed != 1) {
            return 0;
        }
    }
    gTransitionXFF48E8 = 0.0f;
    gTransitionAlternateXFF48EC = 0.0f;
    gTransitionYFF48F0 = 0.0f;
    gTransitionAlternateYFF48F4 = 0.0f;
    gTransitionVelocityFF48F8 = 0.0f;

    std::int32_t nextState;
    if ((session.WorldScene().map.crypt->sceneTransitionValue == 2)) {
        nextState = 3;
    } else if ((session.WorldScene().map.crypt->sceneTransitionValue == 3)) {
        nextState = 4;
    } else {
        return 1;
    }
    session.WorldScene().map.crypt->sceneTransitionValue = static_cast<std::int32_t>(nextState);
    return 1;
}

// 原[51E0D0,51EBE0)：完整反向过渡；6/7/8初次预计算与恢复在同次调用完成。
std::int32_t ProcessSceneSlideIn_51E0D0(
    session::ClientSession& session, const std::int32_t mode, const std::int32_t value, const std::uint32_t payloadBits,
    const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& slide = session.WorldScene().slideTransition;
    auto& gReverseTransitionPhase58B6D4 = slide.reversePhase;
    auto& gReverseTransitionActiveLinesFF276C = slide.reverseActiveLines;
    auto& gReverseTransitionVelocityFF47C4 = slide.reverseVelocity;
    auto& gReverseTransitionXFF4900 = slide.reverseX;
    auto& gReverseTransitionAlternateXFF4904 = slide.reverseAlternateX;
    auto& gReverseTransitionYFF4908 = slide.reverseY;
    auto& gReverseTransitionAlternateYFF490C = slide.reverseAlternateY;
    auto& gTransitionLines = slide.lines;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
    } else {
        const std::uint32_t trigger = gSceneTransitionResetPending_58B6D0;
        std::array<std::int32_t, 4> rectangle {0, 0, 640, 480};
        std::int32_t phase;
        if (trigger == 1) {
            phase = -1;
            gSceneTransitionResetPending_58B6D0 = 0;
            gReverseTransitionPhase58B6D4 = -1;
        } else {
            phase = gReverseTransitionPhase58B6D4;
        }
        const float acceleration = std::bit_cast<float>(payloadBits);
        const bool customAcceleration = acceleration < 0.0f || acceleration > 0.0f;
        const std::int8_t step = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
        constexpr float initialSpeedY = 17.4F;
        constexpr float initialSpeedX = 22.8F;
        constexpr float initialY = 513.2F;
        constexpr float initialNegativeY = -513.2F;
        constexpr float initialX = 661.0F;
        constexpr float initialNegativeX = -661.0F;
        constexpr float defaultX = 0.4F;
        constexpr float defaultY = 0.3F;
        auto& speeds = gTransitionLines.speed;
        auto& offsetsX = gTransitionLines.x;
        auto& offsetsY = gTransitionLines.y;
        switch (mode) {
        case 0: {
            double position;
            if (phase == -1) {
                position = initialY;
                gReverseTransitionVelocityFF47C4 = initialSpeedY;
                gReverseTransitionXFF4900 = 0.0f;
                position -= gReverseTransitionVelocityFF47C4;
                gReverseTransitionPhase58B6D4 = 0;
            } else {
                position = static_cast<double>(gReverseTransitionYFF4908)
                    - gReverseTransitionVelocityFF47C4;
            }
            gReverseTransitionYFF4908 = static_cast<float>(position);
            break;
        }
        case 1:
        case 5: {
            double position;
            if (phase == -1) {
                position = initialNegativeY;
                gReverseTransitionXFF4900 = 0.0f;
                if (mode == 5) {
                    gReverseTransitionAlternateYFF490C = initialY;
                }
                gReverseTransitionVelocityFF47C4 = initialSpeedY;
                gReverseTransitionPhase58B6D4 = 0;
            } else {
                position = gReverseTransitionYFF4908;
            }
            gReverseTransitionYFF4908 = static_cast<float>(
                gReverseTransitionVelocityFF47C4 + position);
            if (mode == 5) {
                gReverseTransitionAlternateYFF490C = static_cast<float>(
                    static_cast<double>(gReverseTransitionAlternateYFF490C)
                    - gReverseTransitionVelocityFF47C4);
            }
            break;
        }
        case 2: {
            double position;
            if (phase == -1) {
                position = initialX;
                gReverseTransitionVelocityFF47C4 = initialSpeedX;
                gReverseTransitionYFF4908 = 0.0f;
                position -= gReverseTransitionVelocityFF47C4;
                gReverseTransitionPhase58B6D4 = 0;
            } else {
                position = static_cast<double>(gReverseTransitionXFF4900)
                    - gReverseTransitionVelocityFF47C4;
            }
            gReverseTransitionXFF4900 = static_cast<float>(position);
            break;
        }
        case 3:
        case 4: {
            double position;
            if (phase == -1) {
                position = initialNegativeX;
                if (mode == 4) {
                    gReverseTransitionAlternateXFF4904 = initialX;
                }
                gReverseTransitionYFF4908 = 0.0f;
                gReverseTransitionVelocityFF47C4 = initialSpeedX;
                gReverseTransitionPhase58B6D4 = 0;
            } else {
                position = gReverseTransitionXFF4900;
            }
            gReverseTransitionXFF4900 = static_cast<float>(
                gReverseTransitionVelocityFF47C4 + position);
            if (mode == 4) {
                gReverseTransitionAlternateXFF4904 = static_cast<float>(
                    static_cast<double>(gReverseTransitionAlternateXFF4904)
                    - gReverseTransitionVelocityFF47C4);
            }
            break;
        }
        case 6: {
            std::int32_t active;
            if (phase == -1) {
                std::fill_n(speeds.begin(), 480, 0.0f);
                std::fill_n(offsetsX.begin(), 480, 0.0f);
                gReverseTransitionVelocityFF47C4 = customAcceleration ? acceleration : 1.0f;
                active = 0;
                gReverseTransitionPhase58B6D4 = 0;
                for (;;) {
                    for (std::int32_t index = 0; index < active; ++index) {
                        if ((index & 1) != 0) {
                            const double speed = static_cast<double>(gReverseTransitionVelocityFF47C4)
                                + speeds[index];
                            speeds[index] = static_cast<float>(speed);
                            offsetsX[index] = static_cast<float>(
                                speed + offsetsX[index]);
                            const std::int32_t reverse = 480 - index;
                            const double reverseSpeed = static_cast<double>(gReverseTransitionVelocityFF47C4)
                                + speeds[reverse];
                            speeds[reverse] = static_cast<float>(reverseSpeed);
                            offsetsX[reverse] = static_cast<float>(
                                reverseSpeed + offsetsX[reverse]);
                        } else {
                            const double speed = static_cast<double>(speeds[index])
                                - gReverseTransitionVelocityFF47C4;
                            speeds[index] = static_cast<float>(speed);
                            offsetsX[index] = static_cast<float>(
                                speed + offsetsX[index]);
                            const std::int32_t reverse = 478 - index;
                            const double reverseSpeed = static_cast<double>(speeds[reverse])
                                - gReverseTransitionVelocityFF47C4;
                            speeds[reverse] = static_cast<float>(reverseSpeed);
                            offsetsX[reverse] = static_cast<float>(
                                reverseSpeed + offsetsX[reverse]);
                        }
                    }
                    active += step != 0 ? step : 4;
                    if (active > 240) {
                        active = 240;
                    }
                    if (!(offsetsX[241] >= -640.0f)) {
                        break;
                    }
                    if (offsetsX[241] > 640.0f) {
                        break;
                    }
                }
            } else {
                active = gReverseTransitionActiveLinesFF276C;
            }
            // 原恢复固定240对，与局部active无关；到阈值只清位移，不清速度。
            for (std::int32_t index = 0; index < 240; ++index) {
                if ((index & 1) != 0) {
                    if (offsetsX[index] > 1.0f) {
                        offsetsX[index] = static_cast<float>(
                            static_cast<double>(offsetsX[index]) - speeds[index]);
                        speeds[index] = static_cast<float>(
                            static_cast<double>(speeds[index])
                            - gReverseTransitionVelocityFF47C4);
                    } else {
                        offsetsX[index] = 0.0f;
                    }
                    const std::int32_t reverse = 480 - index;
                    if (offsetsX[reverse] > 1.0f) {
                        offsetsX[reverse] = static_cast<float>(
                            static_cast<double>(offsetsX[reverse]) - speeds[reverse]);
                        speeds[reverse] = static_cast<float>(
                            static_cast<double>(speeds[reverse])
                            - gReverseTransitionVelocityFF47C4);
                    } else {
                        offsetsX[reverse] = 0.0f;
                    }
                } else {
                    if (!(offsetsX[index] >= -1.0f)) {
                        offsetsX[index] = static_cast<float>(
                            static_cast<double>(offsetsX[index]) - speeds[index]);
                        speeds[index] = static_cast<float>(
                            static_cast<double>(gReverseTransitionVelocityFF47C4)
                            + speeds[index]);
                    } else {
                        offsetsX[index] = 0.0f;
                    }
                    const std::int32_t reverse = 478 - index;
                    if (!(offsetsX[reverse] >= -1.0f)) {
                        offsetsX[reverse] = static_cast<float>(
                            static_cast<double>(offsetsX[reverse]) - speeds[reverse]);
                        speeds[reverse] = static_cast<float>(
                            static_cast<double>(gReverseTransitionVelocityFF47C4)
                            + speeds[reverse]);
                    } else {
                        offsetsX[reverse] = 0.0f;
                    }
                }
            }
            active += step != 0 ? step : 1;
            gReverseTransitionActiveLinesFF276C = active;
            if (active > 240) {
                gReverseTransitionActiveLinesFF276C = 240;
            }
            const float leadingOffset = offsetsX[0];
            if (!(leadingOffset < 0.0f || leadingOffset > 0.0f)) {
                gReverseTransitionPhase58B6D4 = 1;
            }
            break;
        }
        case 7: {
            std::int32_t active;
            if (phase == -1) {
                std::fill_n(speeds.begin(), 480, 0.0f);
                for (std::int32_t index = 0; index < 480; ++index) {
                    offsetsY[index] = static_cast<float>(index);
                }
                gReverseTransitionVelocityFF47C4 = customAcceleration ? acceleration : 1.0f;
                active = 0;
                gReverseTransitionPhase58B6D4 = 0;
                gReverseTransitionActiveLinesFF276C = 0;
                for (;;) {
                    for (std::int32_t index = 0; index < active; ++index) {
                        const std::int32_t reverse = 480 - index;
                        if (reverse >= 240) {
                            const double speed = static_cast<double>(speeds[index])
                                - gReverseTransitionVelocityFF47C4;
                            speeds[index] = static_cast<float>(speed);
                            offsetsY[index] = static_cast<float>(
                                speed + offsetsY[index]);
                            if (reverse > 240) {
                                const double reverseSpeed = static_cast<double>(gReverseTransitionVelocityFF47C4)
                                    + speeds[reverse];
                                speeds[reverse] = static_cast<float>(reverseSpeed);
                                offsetsY[reverse] = static_cast<float>(
                                    reverseSpeed + offsetsY[reverse]);
                            }
                        }
                    }
                    if (active < 241) {
                        active += step != 0 ? step : 4;
                    }
                    if (!(offsetsY[241] >= -640.0f)) {
                        break;
                    }
                    if (offsetsY[241] > 640.0f) {
                        break;
                    }
                }
                gReverseTransitionActiveLinesFF276C = active;
            } else {
                active = gReverseTransitionActiveLinesFF276C;
            }
            for (std::int32_t index = 0; index < active; ++index) {
                const std::int32_t reverse = 480 - index;
                if (reverse >= 240) {
                    offsetsY[index] = static_cast<float>(
                        static_cast<double>(offsetsY[index]) - speeds[index]);
                    speeds[index] = static_cast<float>(
                        static_cast<double>(gReverseTransitionVelocityFF47C4)
                        + speeds[index]);
                    if (reverse > 240) {
                        offsetsY[reverse] = static_cast<float>(
                            static_cast<double>(offsetsY[reverse]) - speeds[reverse]);
                        speeds[reverse] = static_cast<float>(
                            static_cast<double>(speeds[reverse])
                            - gReverseTransitionVelocityFF47C4);
                    }
                }
            }
            if (offsetsY[240] >= 240.0f) {
                active -= step != 0 ? step : 4;
                gReverseTransitionActiveLinesFF276C = active;
                if (active < 0) {
                    gReverseTransitionActiveLinesFF276C = 0;
                }
            }
            if (offsetsY[0] >= 0.0f) {
                gReverseTransitionPhase58B6D4 = 1;
            }
            break;
        }
        case 8: {
            std::int32_t active;
            if (phase == -1) {
                std::fill_n(speeds.begin(), 480, 0.0f);
                for (std::int32_t index = 0; index < 480; ++index) {
                    offsetsY[index] = static_cast<float>(index);
                }
                gReverseTransitionVelocityFF47C4 = customAcceleration ? acceleration : 1.0f;
                active = 0;
                gReverseTransitionPhase58B6D4 = 0;
                do {
                    const std::int32_t first = 479 - active;
                    for (std::int32_t index = 479; index >= first; --index) {
                        if (index >= 0) {
                            const float speed = static_cast<float>(
                                static_cast<double>(speeds[index])
                                - gReverseTransitionVelocityFF47C4);
                            speeds[index] = speed;
                            if (speed > -100.0f) {
                                offsetsY[index] = static_cast<float>(
                                    static_cast<double>(speed) + offsetsY[index]);
                            } else {
                                offsetsY[index] = static_cast<float>(
                                    offsetsY[index] - 100.0);
                            }
                        }
                    }
                    active += step != 0 ? step : 16;
                    if (active > 480) {
                        active = 480;
                    }
                } while (offsetsY[0] >= 0.0f);
                gReverseTransitionActiveLinesFF276C = active;
            } else {
                active = gReverseTransitionActiveLinesFF276C;
            }
            const std::int32_t first = 479 - active;
            for (std::int32_t index = 479; index >= first; --index) {
                if (index >= 0) {
                    const float oldSpeed = speeds[index];
                    const double position = offsetsY[index];
                    if (oldSpeed > -100.0f) {
                        offsetsY[index] = static_cast<float>(
                            position - speeds[index]);
                    } else {
                        offsetsY[index] = static_cast<float>(position + 100.0);
                    }
                    speeds[index] = static_cast<float>(
                        static_cast<double>(gReverseTransitionVelocityFF47C4)
                        + speeds[index]);
                }
            }
            if (offsetsY[0] >= 0.0f) {
                active -= step != 0 ? step : 16;
                gReverseTransitionActiveLinesFF276C = active;
                if (active < 0) {
                    gReverseTransitionActiveLinesFF276C = 0;
                }
            }
            if (offsetsY[479] >= 479.0f) {
                gReverseTransitionPhase58B6D4 = 1;
            }
            break;
        }
        default:
            break;
        }
        // 原0..5共用51E33C；完成比较使用FST之前的未舍入新速度。
        if (mode >= 0 && mode <= 5) {
            const float decrement = customAcceleration ? acceleration
                : (mode >= 2 && mode <= 4 ? defaultX : defaultY);
            const double velocity = static_cast<double>(gReverseTransitionVelocityFF47C4)
                - decrement;
            gReverseTransitionVelocityFF47C4 = static_cast<float>(velocity);
            if (!(velocity > 0.0)) {
                gReverseTransitionPhase58B6D4 = 1;
            }
        }

        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        switch (mode) {
        case 4:
            for (std::int32_t row = 0; row < 480; ++row) {
                render::TextureSurface* const source = render::gCpuTempSurface;
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                const std::int32_t x = TruncateTransitionCoordinate(
                    (row & 1) != 0 ? gReverseTransitionXFF4900 : gReverseTransitionAlternateXFF4904);
                static_cast<void>(DrawTransitionRectangle(
                    static_cast<std::int16_t>(x), static_cast<std::int16_t>(row), rectangle, source));
            }
            break;
        case 5:
            for (std::int32_t row = 0; row < 480; ++row) {
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                render::TextureSurface* const source = render::gCpuTempSurface;
                const std::int32_t y = TruncateTransitionCoordinate(
                    (row & 1) != 0 ? gReverseTransitionYFF4908 : gReverseTransitionAlternateYFF490C);
                static_cast<void>(DrawTransitionRectangle(
                    0, static_cast<std::int16_t>(row + y), rectangle, source));
            }
            break;
        case 6:
            for (std::int32_t row = 0; row < 480; ++row) {
                render::TextureSurface* const source = render::gCpuTempSurface;
                const double position = offsetsX[row];
                rectangle[1] = row;
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                const std::int32_t x = TruncateTransitionCoordinate(position);
                static_cast<void>(DrawTransitionRectangle(
                    static_cast<std::int16_t>(x), static_cast<std::int16_t>(row), rectangle, source));
            }
            break;
        case 7:
        case 8:
            for (std::int32_t row = 0; row < 480; ++row) {
                render::TextureSurface* const source = render::gCpuTempSurface;
                rectangle[1] = row;
                const double position = offsetsY[row];
                rectangle[3] = row + 1;
                rectangle[0] = 0;
                rectangle[2] = 640;
                const std::int32_t y = TruncateTransitionCoordinate(position);
                static_cast<void>(DrawTransitionRectangle(
                    0, static_cast<std::int16_t>(y), rectangle, source));
            }
            break;
        default: {
            render::TextureSurface* const source = render::gCpuTempSurface;
            const std::int32_t y = TruncateTransitionCoordinate(gReverseTransitionYFF4908);
            const std::int32_t x = TruncateTransitionCoordinate(gReverseTransitionXFF4900);
            static_cast<void>(DrawTransitionRectangle(
                static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), rectangle, source));
            break;
        }
        }
        if (gReverseTransitionPhase58B6D4 != 1) {
            return 0;
        }
    }
    std::int32_t nextState;
    if ((session.WorldScene().map.crypt->sceneTransitionValue == 2)) {
        nextState = 3;
    } else if ((session.WorldScene().map.crypt->sceneTransitionValue == 3)) {
        nextState = 4;
    } else {
        gReverseTransitionPhase58B6D4 = -1;
        return 1;
    }
    session.WorldScene().map.crypt->sceneTransitionValue = static_cast<std::int32_t>(nextState);
    gReverseTransitionPhase58B6D4 = -1;
    return 1;
}

// 原[51EC10,51EF75)：四块画面分离/合拢，坐标发布和阈值清零沿原序。
std::int32_t ProcessSceneQuadrantTransition_51EC10(
    session::ClientSession& session, const std::int32_t mode, const std::int32_t value, const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& gQuadrantTransitionPhase58B6D8 = session.WorldScene().quadrantTransition.phase;
    auto& gQuadrantTransitionXFF275C = session.WorldScene().quadrantTransition.x;
    auto& gQuadrantTransitionYFF47D0 = session.WorldScene().quadrantTransition.y;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
    } else {
        std::array<std::array<std::int32_t, 4>, 4> rectangles {{
            {0, 0, 320, 240},
            {320, 0, 640, 240},
            {0, 240, 320, 480},
            {320, 240, 640, 480},
        }};
        const std::int8_t lowStep = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
        const std::int32_t step = lowStep != 0 ? lowStep : 4;
        std::int32_t phase;
        if (gSceneTransitionResetPending_58B6D0 == 1) {
            phase = -1;
            gSceneTransitionResetPending_58B6D0 = 0;
            gQuadrantTransitionPhase58B6D8 = -1;
        } else {
            phase = gQuadrantTransitionPhase58B6D8;
        }

        if (mode == 1) {
            std::int32_t x0;
            std::int32_t x1;
            std::int32_t x2;
            std::int32_t y0;
            std::int32_t y1;
            if (phase == -1) {
                x0 = -280;
                x1 = 600;
                y0 = -280;
                y1 = -280;
                x2 = -280;
                gQuadrantTransitionYFF47D0[2] = 520;
                gQuadrantTransitionXFF275C[3] = 600;
                gQuadrantTransitionYFF47D0[3] = 520;
                gQuadrantTransitionPhase58B6D8 = 0;
            } else {
                x2 = gQuadrantTransitionXFF275C[2];
                x1 = gQuadrantTransitionXFF275C[1];
                x0 = gQuadrantTransitionXFF275C[0];
                y1 = gQuadrantTransitionYFF47D0[1];
                y0 = gQuadrantTransitionYFF47D0[0];
            }
            std::int32_t y2 = gQuadrantTransitionYFF47D0[2];
            x0 += step;
            y2 -= step;
            y0 += step;
            gQuadrantTransitionYFF47D0[2] = y2;
            std::int32_t x3 = gQuadrantTransitionXFF275C[3];
            x3 -= step;
            x1 -= step;
            gQuadrantTransitionXFF275C[3] = x3;
            std::int32_t y3 = gQuadrantTransitionYFF47D0[3];
            y3 -= step;
            y1 += step;
            gQuadrantTransitionYFF47D0[3] = y3;
            x2 += step;
            gQuadrantTransitionXFF275C[0] = x0;
            gQuadrantTransitionYFF47D0[0] = y0;
            gQuadrantTransitionXFF275C[1] = x1;
            gQuadrantTransitionYFF47D0[1] = y1;
            gQuadrantTransitionXFF275C[2] = x2;
            if (x0 > 0) {
                x0 = 0;
                gQuadrantTransitionXFF275C[0] = 0;
            }
            if (y0 > 0) {
                gQuadrantTransitionYFF47D0[0] = 0;
            }
            if (x1 < 320) {
                gQuadrantTransitionXFF275C[1] = 0;
            }
            if (y1 > 0) {
                gQuadrantTransitionYFF47D0[1] = 0;
            }
            if (x2 > 0) {
                gQuadrantTransitionXFF275C[2] = 0;
            }
            if (gQuadrantTransitionYFF47D0[2] < 240) {
                gQuadrantTransitionYFF47D0[2] = 0;
            }
            if (gQuadrantTransitionXFF275C[3] < 320) {
                gQuadrantTransitionXFF275C[3] = 0;
            }
            if (gQuadrantTransitionYFF47D0[3] < 240) {
                gQuadrantTransitionYFF47D0[3] = 0;
            }
            if (x0 >= 0) {
                gQuadrantTransitionPhase58B6D8 = 1;
            }
        } else if (mode == 0) {
            std::int32_t x0;
            if (phase == -1) {
                x0 = 0;
                gQuadrantTransitionYFF47D0[0] = 0;
                gQuadrantTransitionXFF275C[1] = 320;
                gQuadrantTransitionYFF47D0[1] = 0;
                gQuadrantTransitionXFF275C[2] = 0;
                gQuadrantTransitionYFF47D0[2] = 240;
                gQuadrantTransitionXFF275C[3] = 320;
                gQuadrantTransitionYFF47D0[3] = 240;
                gQuadrantTransitionPhase58B6D8 = 0;
            } else {
                x0 = gQuadrantTransitionXFF275C[0];
            }
            std::int32_t y0 = gQuadrantTransitionYFF47D0[0];
            std::int32_t x1 = gQuadrantTransitionXFF275C[1];
            std::int32_t y1 = gQuadrantTransitionYFF47D0[1];
            y0 -= step;
            gQuadrantTransitionYFF47D0[0] = y0;
            std::int32_t x2 = gQuadrantTransitionXFF275C[2];
            x1 += step;
            y1 -= step;
            x2 -= step;
            gQuadrantTransitionXFF275C[1] = x1;
            std::int32_t y2 = gQuadrantTransitionYFF47D0[2];
            gQuadrantTransitionYFF47D0[1] = y1;
            std::int32_t x3 = gQuadrantTransitionXFF275C[3];
            gQuadrantTransitionXFF275C[2] = x2;
            std::int32_t y3 = gQuadrantTransitionYFF47D0[3];
            x0 -= step;
            y2 += step;
            x3 += step;
            y3 += step;
            gQuadrantTransitionXFF275C[0] = x0;
            gQuadrantTransitionYFF47D0[2] = y2;
            gQuadrantTransitionXFF275C[3] = x3;
            gQuadrantTransitionYFF47D0[3] = y3;
            if (x0 <= -320) {
                gQuadrantTransitionPhase58B6D8 = 1;
            }
        }

        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        for (std::size_t index = 0; index < 4; ++index) {
            render::TextureSurface* const source = render::gCpuTempSurface;
            const auto y = static_cast<std::int16_t>(gQuadrantTransitionYFF47D0[index]);
            const auto x = static_cast<std::int16_t>(gQuadrantTransitionXFF275C[index]);
            static_cast<void>(DrawTransitionRectangle(x, y, rectangles[index], source));
        }
        if (gQuadrantTransitionPhase58B6D8 != 1) {
            return 0;
        }
    }
    std::int32_t nextState;
    if ((session.WorldScene().map.crypt->sceneTransitionValue == 2)) {
        nextState = 3;
    } else if ((session.WorldScene().map.crypt->sceneTransitionValue == 3)) {
        nextState = 4;
    } else {
        gQuadrantTransitionPhase58B6D8 = -1;
        return 1;
    }
    session.WorldScene().map.crypt->sceneTransitionValue = static_cast<std::int32_t>(nextState);
    gQuadrantTransitionPhase58B6D8 = -1;
    return 1;
}

// 原[51EF80,51F5F5)：64画块随机显隐/下落；候选仅在原拒绝路径重抽。
std::int32_t ProcessSceneRandomTileTransition_51EF80(
    session::ClientSession& session, const std::int32_t mode, const std::int32_t value, const std::uint32_t payloadBits,
    const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& tile = session.WorldScene().tileTransition;
    auto& gTileTransitionPhase58B6DC = tile.phase;
    auto& gTileTransitionCompletedFF46C0 = tile.completed;
    auto& gTileTransitionStartedFF28BC = tile.started;
    auto& gTileTransitionStateFF27B8 = tile.state;
    auto& gTileTransitionSpeedFF46C4 = tile.speed;
    auto& gTileTransitionSourceYFF47E4 = tile.sourceY;
    auto& gTileTransitionYFF0D7C = tile.y;
    auto& gTileTransitionXFF265C = tile.x;
    auto& gTileTransitionSourceXFF0E7C = tile.sourceX;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
    } else {
        std::int32_t selected = platform::RandomRange_46FAF0(0, 63);
        std::int32_t acceleration = static_cast<std::int32_t>(
            static_cast<std::int64_t>(std::bit_cast<float>(payloadBits)));
        if (acceleration < 1) {
            acceleration = 1;
        }
        const std::int8_t lowCount = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
        const std::int32_t count = lowCount != 0 ? lowCount : 1;
        std::int32_t phase;
        if (gSceneTransitionResetPending_58B6D0 == 1) {
            phase = -1;
            gSceneTransitionResetPending_58B6D0 = 0;
            gTileTransitionPhase58B6DC = -1;
        } else {
            phase = gTileTransitionPhase58B6DC;
        }
        if (phase == -1 && mode >= 0 && mode <= 3) {
            InitializeTileTransitionGrid(tile, mode == 0 ? 1 : (mode == 2 ? 2 : 0), mode == 3);
            gTileTransitionPhase58B6DC = 0;
            gTileTransitionCompletedFF46C0 = 0;
            if (mode >= 2) {
                gTileTransitionStartedFF28BC = 0;
            }
        }
        switch (mode) {
        case 0:
            for (std::int32_t index = 0; index < count; ++index) {
                while (gTileTransitionStateFF27B8[selected] == 0) {
                    selected = platform::RandomRange_46FAF0(0, 63);
                }
                const std::int32_t completed = gTileTransitionCompletedFF46C0;
                gTileTransitionStateFF27B8[selected] = 0;
                const std::int32_t next = completed + 1;
                gTileTransitionCompletedFF46C0 = next;
                if (next >= 64) {
                    gTileTransitionPhase58B6DC = 1;
                    break;
                }
            }
            break;
        case 1:
            for (std::int32_t index = 0; index < count; ++index) {
                while (gTileTransitionStateFF27B8[selected] == 1) {
                    selected = platform::RandomRange_46FAF0(0, 63);
                }
                const std::int32_t next = gTileTransitionCompletedFF46C0 + 1;
                gTileTransitionStateFF27B8[selected] = 1;
                gTileTransitionCompletedFF46C0 = next;
                if (next >= 64) {
                    gTileTransitionPhase58B6DC = 1;
                    break;
                }
            }
            break;
        case 2: {
            for (std::int32_t index = 0; index < count; ++index) {
                if (gTileTransitionStartedFF28BC >= 64) {
                    break;
                }
                while (gTileTransitionStateFF27B8[selected] <= 1) {
                    selected = platform::RandomRange_46FAF0(0, 63);
                }
                const std::int32_t started = gTileTransitionStartedFF28BC;
                gTileTransitionStateFF27B8[selected] = 1;
                gTileTransitionStartedFF28BC = started + 1;
            }
            std::int32_t completed = gTileTransitionCompletedFF46C0;
            for (std::int32_t index = 0; index < 64; ++index) {
                if (gTileTransitionStateFF27B8[index] == 1) {
                    const std::int32_t oldSpeed = gTileTransitionSpeedFF46C4[index];
                    const std::int32_t oldY = gTileTransitionYFF0D7C[index];
                    const std::int32_t speed = oldSpeed + acceleration;
                    gTileTransitionSpeedFF46C4[index] = speed;
                    const std::int32_t y = oldY + speed;
                    gTileTransitionYFF0D7C[index] = y;
                    if (y >= 500) {
                        gTileTransitionStateFF27B8[index] = 0;
                        ++completed;
                    }
                }
            }
            gTileTransitionCompletedFF46C0 = completed;
            if (completed >= 64) {
                gTileTransitionPhase58B6DC = 1;
            }
            break;
        }
        case 3:
            for (std::int32_t index = 0; index < count; ++index) {
                if (gTileTransitionStartedFF28BC >= 64) {
                    break;
                }
                while (gTileTransitionStateFF27B8[selected] >= 1) {
                    selected = platform::RandomRange_46FAF0(0, 63);
                }
                const std::int32_t started = gTileTransitionStartedFF28BC;
                gTileTransitionStateFF27B8[selected] = 1;
                gTileTransitionStartedFF28BC = started + 1;
            }
            for (std::int32_t index = 0; index < 64; ++index) {
                if (gTileTransitionStateFF27B8[index] == 1) {
                    const std::int32_t oldSpeed = gTileTransitionSpeedFF46C4[index];
                    const std::int32_t oldY = gTileTransitionYFF0D7C[index];
                    const std::int32_t speed = oldSpeed + acceleration;
                    gTileTransitionSpeedFF46C4[index] = speed;
                    const std::int32_t y = oldY + speed;
                    const std::int32_t sourceY = gTileTransitionSourceYFF47E4[index];
                    gTileTransitionYFF0D7C[index] = y;
                    if (y >= sourceY) {
                        gTileTransitionYFF0D7C[index] = sourceY;
                        const std::int32_t next = gTileTransitionCompletedFF46C0 + 1;
                        gTileTransitionStateFF27B8[index] = 2;
                        gTileTransitionCompletedFF46C0 = next;
                    }
                }
            }
            if (gTileTransitionCompletedFF46C0 >= 64) {
                gTileTransitionPhase58B6DC = 1;
            }
            break;
        default:
            break;
        }

        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        std::array<std::int32_t, 4> rectangle;
        // 原两遍有不同的源读取顺序，先画状态2再画状态1。
        for (std::int32_t index = 0; index < 64; ++index) {
            if (gTileTransitionStateFF27B8[index] == 2) {
                const std::int32_t sourceX = gTileTransitionSourceXFF0E7C[index];
                const std::int32_t sourceY = gTileTransitionSourceYFF47E4[index];
                const auto y = static_cast<std::int16_t>(gTileTransitionYFF0D7C[index]);
                rectangle[0] = sourceX;
                rectangle[1] = sourceY;
                rectangle[2] = sourceX + 80;
                render::TextureSurface* const source = render::gCpuTempSurface;
                rectangle[3] = sourceY + 60;
                const auto x = static_cast<std::int16_t>(gTileTransitionXFF265C[index]);
                static_cast<void>(DrawTransitionRectangle(x, y, rectangle, source));
            }
        }
        for (std::int32_t index = 0; index < 64; ++index) {
            if (gTileTransitionStateFF27B8[index] == 1) {
                const std::int32_t sourceY = gTileTransitionSourceYFF47E4[index];
                const std::int32_t sourceX = gTileTransitionSourceXFF0E7C[index];
                rectangle[1] = sourceY;
                rectangle[0] = sourceX;
                rectangle[3] = sourceY + 60;
                render::TextureSurface* const source = render::gCpuTempSurface;
                rectangle[2] = sourceX + 80;
                const auto y = static_cast<std::int16_t>(gTileTransitionYFF0D7C[index]);
                const auto x = static_cast<std::int16_t>(gTileTransitionXFF265C[index]);
                static_cast<void>(DrawTransitionRectangle(x, y, rectangle, source));
            }
        }
        if (gTileTransitionPhase58B6DC != 1) {
            return 0;
        }
    }
    std::int32_t nextState;
    if ((session.WorldScene().map.crypt->sceneTransitionValue == 2)) {
        nextState = 3;
    } else if ((session.WorldScene().map.crypt->sceneTransitionValue == 3)) {
        nextState = 4;
    } else {
        gTileTransitionPhase58B6DC = -1;
        return 1;
    }
    session.WorldScene().map.crypt->sceneTransitionValue = static_cast<std::int32_t>(nextState);
    gTileTransitionPhase58B6DC = -1;
    return 1;
}

// 原[51F610,51F85F)：960个20x16画块直接BltFast，绘制后才推进共享比例。
std::int32_t ProcessSceneGridScaleTransition_51F610(
    session::ClientSession& session, const std::int32_t value, const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& gImageTransitionInitializedFF4910 = session.WorldScene().imageTransition.initialized;
    auto& gImageTransitionScaleFF0D78 = session.WorldScene().imageTransition.scale;
    auto& gGridTransitionOffsetsFF28C0 = session.WorldScene().imageTransition.offsets;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
    } else {
        bool initialize;
        if (gSceneTransitionResetPending_58B6D0 == 1) {
            gSceneTransitionResetPending_58B6D0 = 0;
            initialize = true;
        } else {
            initialize = gImageTransitionInitializedFF4910 == 0;
        }
        if (initialize) {
            gImageTransitionInitializedFF4910 = 1;
            std::size_t index = 0;
            for (std::int32_t y = -232; y < 248; y += 16) {
                for (std::int32_t x = -310; x < 330; x += 20) {
                    gGridTransitionOffsetsFF28C0[index].x = x;
                    gGridTransitionOffsetsFF28C0[index].y = y;
                    ++index;
                }
            }
            gImageTransitionScaleFF0D78 = value >= 0 ? 0 : 64;
        }

        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        std::int32_t index = 959;
        for (std::int32_t sourceY = 464; sourceY >= 0; sourceY -= 16) {
            for (std::int32_t sourceX = 620; sourceX >= 0; sourceX -= 20) {
                const std::int32_t scale = gImageTransitionScaleFF0D78;
                std::array<std::int32_t, 4> rectangle;
                rectangle[1] = sourceY;
                rectangle[3] = sourceY + 16;
                const std::int32_t yProduct = gGridTransitionOffsetsFF28C0[index].y * scale;
                rectangle[0] = sourceX;
                rectangle[2] = sourceX + 20;
                render::TextureSurface* const source = render::gCpuTempSurface;
                const std::int32_t y = yProduct / 64 + 232;
                const std::int32_t xProduct = gGridTransitionOffsetsFF28C0[index].x * scale;
                const std::int32_t x = xProduct / 64 + 310;
                static_cast<void>(DrawTransitionRectangle(
                    x, y, rectangle, source, TransitionCopyMode::Direct));
                --index;
            }
        }
        const std::int32_t next = gImageTransitionScaleFF0D78 + value;
        gImageTransitionScaleFF0D78 = next;
        if (value < 0 ? next >= 0 : next <= 64) {
            return 0;
        }
    }

    std::int32_t nextState;
    if ((session.WorldScene().map.crypt->sceneTransitionValue == 2)) {
        nextState = 3;
    } else if ((session.WorldScene().map.crypt->sceneTransitionValue == 3)) {
        nextState = 4;
    } else {
        gImageTransitionInitializedFF4910 = 0;
        return 1;
    }
    session.WorldScene().map.crypt->sceneTransitionValue = static_cast<std::int32_t>(nextState);
    gImageTransitionInitializedFF4910 = 0;
    return 1;
}

enum class ScanlineOrigin {
    Top,
    Bottom,
};

// 原51F860/51FA70的相同入口/推进尾；两者只改变逐行采样及目标方向。
static std::int32_t ProcessScanlineTransition(
    session::ClientSession& session, const std::int32_t direction, const std::int32_t value, const ScanlineOrigin origin,
    const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& gImageTransitionInitializedFF4910 = session.WorldScene().imageTransition.initialized;
    auto& gImageTransitionScaleFF0D78 = session.WorldScene().imageTransition.scale;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
    } else {
        const std::uint32_t trigger = gSceneTransitionResetPending_58B6D0;
        std::array<std::int32_t, 4> rectangle {0, 0, 640, 0};
        bool initialize;
        if (trigger == 1) {
            gSceneTransitionResetPending_58B6D0 = 0;
            initialize = true;
        } else {
            initialize = gImageTransitionInitializedFF4910 == 0;
        }
        if (initialize) {
            gImageTransitionInitializedFF4910 = 1;
            gImageTransitionScaleFF0D78 = direction >= 0 ? 0 : 480;
        }

        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
        std::int32_t scale = gImageTransitionScaleFF0D78;
        if (scale > 0) {
            std::int32_t row = 0;
            std::int32_t numerator = 0;
            do {
                const std::int32_t sampledRow = numerator / scale;
                rectangle[1] = origin == ScanlineOrigin::Bottom ? 480 - sampledRow : sampledRow;
                rectangle[3] = rectangle[1] + 1;
                render::TextureSurface* const source = render::gCpuTempSurface;
                const std::int32_t destinationY = origin == ScanlineOrigin::Bottom ? 480 - row : row;
                static_cast<void>(DrawTransitionRectangle(
                    0, destinationY, rectangle, source, TransitionCopyMode::Direct));
                scale = gImageTransitionScaleFF0D78;
                ++row;
                numerator += 480;
            } while (row < scale);
        }
        std::int32_t step = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
        if (step == 0) {
            step = 8;
        }
        const std::int32_t next = direction < 0 ? scale - step : scale + step;
        gImageTransitionScaleFF0D78 = next;
        if (direction < 0 ? next >= 0 : next <= 480) {
            return 0;
        }
    }

    std::int32_t nextState;
    if ((session.WorldScene().map.crypt->sceneTransitionValue == 2)) {
        nextState = 3;
    } else if ((session.WorldScene().map.crypt->sceneTransitionValue == 3)) {
        nextState = 4;
    } else {
        gImageTransitionInitializedFF4910 = 0;
        return 1;
    }
    std::optional<platform::LegacyCryptInt> temporary;
    temporary.emplace(static_cast<std::int32_t>(nextState));
    if (direction < 0) {
        const std::uint32_t mask = temporary->mask;
        const std::uint32_t encoded = temporary->encoded;
        const std::uint8_t readCount = temporary->readCount;
        session.WorldScene().map.crypt->sceneTransitionValue.mask = mask;
        session.WorldScene().map.crypt->sceneTransitionValue.encoded = encoded;
        session.WorldScene().map.crypt->sceneTransitionValue.readCount = readCount;
    } else {
        const std::uint32_t encoded = temporary->encoded;
        const std::uint32_t mask = temporary->mask;
        const std::uint8_t readCount = temporary->readCount;
        session.WorldScene().map.crypt->sceneTransitionValue.encoded = encoded;
        session.WorldScene().map.crypt->sceneTransitionValue.mask = mask;
        session.WorldScene().map.crypt->sceneTransitionValue.readCount = readCount;
    }
    temporary.reset();
    gImageTransitionInitializedFF4910 = 0;
    return 1;
}

// 原函数：0x0051F860。
std::int32_t ProcessTopScanlineTransition_51F860(
    session::ClientSession& session, const std::int32_t direction, const std::int32_t value, const bool completeImmediately)
{
    return ProcessScanlineTransition(session, direction, value, ScanlineOrigin::Top, completeImmediately);
}

// 原函数：0x0051FA70。
std::int32_t ProcessBottomScanlineTransition_51FA70(
    session::ClientSession& session, const std::int32_t direction, const std::int32_t value, const bool completeImmediately)
{
    return ProcessScanlineTransition(session, direction, value, ScanlineOrigin::Bottom, completeImmediately);
}

// 原[51FC90,51FDDA)：中心上下半幅采样，每次直接复制后独立读取比例。
std::int32_t ProcessSceneCenterScanlineTransition_51FC90(
    session::ClientSession& session, const std::int32_t mode, const std::int32_t value, const bool completeImmediately)
{
    auto& gSceneTransitionResetPending_58B6D0 = session.WorldScene().transitionResetPending;
    auto& gHalfTransitionScaleFF0F7C = session.WorldScene().imageTransition.halfScale;
    if (completeImmediately) {
        gSceneTransitionResetPending_58B6D0 = 0;
        return 1;
    }
    std::int32_t step = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(value));
    if (step == 0) {
        step = 8;
    }
    if (gSceneTransitionResetPending_58B6D0 == 1) {
        gSceneTransitionResetPending_58B6D0 = 0;
        // 原AND只作用于CL：非零mode的FFFFFF10加240得到0，而不是256。
        gHalfTransitionScaleFF0F7C = mode == 0 ? 240 : 0;
    }

    static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
    std::int32_t scale = gHalfTransitionScaleFF0F7C;
    std::array<std::int32_t, 4> upperRectangle;
    std::array<std::int32_t, 4> lowerRectangle;
    upperRectangle[0] = 0;
    upperRectangle[2] = 640;
    lowerRectangle[0] = 0;
    lowerRectangle[2] = 640;
    if (scale > 0) {
        std::int32_t row = 0;
        std::int32_t numerator = 0;
        do {
            const std::int32_t upperSample = numerator / scale;
            upperRectangle[1] = 240 - upperSample;
            upperRectangle[3] = upperRectangle[1] + 1;
            render::TextureSurface* const upperSource = render::gCpuTempSurface;
            const std::int32_t upperY = 240 - row;
            static_cast<void>(DrawTransitionRectangle(
                0, upperY, upperRectangle, upperSource, TransitionCopyMode::Direct));

            const std::int32_t lowerSample = numerator / gHalfTransitionScaleFF0F7C;
            render::TextureSurface* const lowerSource = render::gCpuTempSurface;
            const std::int32_t lowerY = row + 240;
            lowerRectangle[1] = lowerSample + 240;
            lowerRectangle[3] = lowerRectangle[1] + 1;
            static_cast<void>(DrawTransitionRectangle(
                0, lowerY, lowerRectangle, lowerSource, TransitionCopyMode::Direct));
            scale = gHalfTransitionScaleFF0F7C;
            ++row;
            numerator += 240;
        } while (row < scale);
    }
    if (mode == 0) {
        const std::int32_t next = scale - step;
        gHalfTransitionScaleFF0F7C = next;
        return next < 0 ? 1 : 0;
    }
    const std::int32_t next = scale + step;
    gHalfTransitionScaleFF0F7C = next;
    return next > 240 ? 1 : 0;
}

// 原函数：0x0045EBB0。
std::int32_t ProcessLogoutScene_45EBB0(session::ClientSession& session)
{
    auto& connection = session.Connection();
    auto& logout = session.WorldScene().logout;
    std::int32_t sceneState = session.WorldScene().sceneState;
    if (sceneState == 0) {
        session.WorldScene().gameplayRepliesSuppressed = 1;
        const std::int32_t transition = ProcessLogoutTransition_45EEE0(session);
        if (transition == 0) {
            return transition;
        }
        cg::login::detail::SaveCurrentClientPreferences_520160(connection);
        logout.transitionPhase = 0;
        DestroyPlayerMapPresence_519D50(session);
        ResetWorldObjectTable_446470(session);
        cg::yobi::YobiClearUp_404D30(session);
        sceneState = session.WorldScene().sceneState;
        ++sceneState;
        session.WorldScene().sceneState = sceneState;
    }

    bool resetFailure = false;
    bool resetMaintenance = false;
    if (sceneState == 1) {
        ResetLogoutScene_45ED80(session);
        ++session.WorldScene().sceneState;
    } else if (sceneState == 2) {
        const std::int32_t result = UpdateLogoutScene_45ED90(session);
        if (result == 1) {
            connection.Shutdown();
            connection.DisconnectState() = 0;
            cg::yobi::YobiClearUp_404D30(session);
            SetCurrentSceneType(session, 2);
        } else if (result == 2) {
            session.WorldScene().sceneState = 200;
            connection.LoginRequests().logoutReplyCode = 0;
            logout.text = LR"(相当抱歉，为了维持良好的游戏环境
目前伺服器暂时进行停机维护。
维护完毕后将重新开机，请稍做等候。)" /* 原常量参考：0x0055CA28。 */;
            resetMaintenance = true;
        } else if (result == -1) {
            connection.Shutdown();
            connection.DisconnectState() = 0;
            session.WorldScene().sceneState = 100;
            logout.text = L"处理登出逾时。" /* 原常量参考：0x0055CA18。 */;
            resetFailure = true;
        } else if (result == -2) {
            connection.Shutdown();
            connection.DisconnectState() = 0;
            session.WorldScene().sceneState = 100;
            logout.text = L"登出处理失败。" /* 原常量参考：0x0055CA08。 */;
            resetFailure = true;
        }
    }

    // 原维护结果直接跳200重置，超时/失败直接跳100重置，均不重复入口分派。
    if (!resetMaintenance) {
        if (resetFailure || session.WorldScene().sceneState == 100) {
            login::ResetLoginMessage(connection);
            ++session.WorldScene().sceneState;
        }
        if (session.WorldScene().sceneState == 101 && login::UpdateLoginMessage(connection, logout.text) != 0) {
            SetCurrentSceneType(session, 2);
        }
        resetMaintenance = session.WorldScene().sceneState == 200;
    }
    if (resetMaintenance) {
        login::ResetLoginMessage(connection);
        ++session.WorldScene().sceneState;
    }
    const std::int32_t finalState = session.WorldScene().sceneState;
    if (finalState == 201) {
        const std::int32_t result = login::UpdateLoginMessage(connection, logout.text);
        if (result == 0) {
            return result;
        }
        connection.Shutdown();
        connection.DisconnectState() = 0;
        cg::yobi::YobiClearUp_404D30(session);
        return SetCurrentSceneType(session, 2);
    }
    return finalState;
}

// 原 [0x45ED80,0x45ED8B)：只清场景 7 阶段槽，不定义返回值。
void ResetLogoutScene_45ED80(session::ClientSession& session)
{
    session.WorldScene().logout.requestPhase = 0;
}

// 原 [0x45ED90,0x45EEDA)：场景 7 请求进度与结果展示。
std::int32_t UpdateLogoutScene_45ED90(session::ClientSession& session)
{
    auto& connection = session.Connection();
    auto& logout = session.WorldScene().logout;
    std::int32_t result = 0;
    if (logout.requestPhase == 0) {
        const std::uint32_t initialTextWidth = static_cast<std::uint32_t>(cg::render::TextMeasure(gText55BAE0, 0));
        logout.requestPhase = 1;
        const std::int32_t columns =
            static_cast<std::int32_t>((initialTextWidth >> 6) + 2U);
        logout.rows = 2;
        logout.columns = columns;
        const std::int32_t actionWidth = columns * 64;
        const std::int32_t actionHeight = logout.rows * 48;
        // 原45ED90按640×480居中；场景7无布局偏移，背景与文字共用当前画布中心。
        const std::int32_t left = (platform::gWindowWidth - actionWidth) / 2;
        const std::int32_t top = (platform::gWindowHeight - actionHeight) / 2;
        logout.top = top;
        logout.left = left;
        logout.action = cg::yobi::CreateModalAction_5044E0(
            session, left, top, actionWidth, actionHeight, 4, 1);
    }

    const std::uint32_t phase = logout.requestPhase;
    if (phase == 1) {
        if (connection.LoginRequests().logoutReplyCode != 2) {
            static_cast<void>(login::detail::BeginLogoutRequest_508C40(connection));
        }
        ++logout.requestPhase;
    } else if (phase == 2) {
        result = login::detail::PollLogoutReply_508C90(connection);
        if (result != 0) {
            cg::yobi::YobiAction* const action = logout.action;
            if (action != nullptr) {
                cg::yobi::MarkDeath(action);
                logout.action = nullptr;
            }
            return result;
        }
    }

    cg::yobi::YobiAction* const action = logout.action;
    if (action != nullptr && cg::yobi::IsYobiActionReady(action, 1)) {
        const std::int32_t rows = logout.rows;
        const std::int32_t top = logout.top;
        const std::int32_t drawY = top + (48 * rows - 16) / 2;
        const std::int32_t textWidth = cg::render::TextMeasure(gText55BAE0, 0);
        const std::int32_t columns = logout.columns;
        const std::int32_t horizontalWidth = columns * 64 - textWidth;
        const std::int32_t left = logout.left;
        const std::int32_t drawX = horizontalWidth / 2 + left;
        static_cast<void>(render::DrawText3_456560(
            static_cast<std::int16_t>(drawX),
            static_cast<std::int16_t>(drawY),
            2, 0, gText55BAE0, 0));
    }
    return result;
}

} // namespace detail

void InitializePlayerRuntimeStorage(session::ClientSession& session)
{
    auto& player = session.WorldScene().player;
    if (player == nullptr) {
        player = std::make_unique<PlayerRuntimeSlots>();
    }
}

void PlayerRuntimeSlots::ClearRaw(std::array<PlayerItemRecord, 28>& items) noexcept
{
    value00 = 0;
    level = 0;
    value08 = 0;
    timerRemaining0C = 0;
    timerMode10 = 0;
    timerTick14 = 0;
    const platform::LegacyCryptInt::RawPayload zero{};
    hp.RestoreRaw(zero);
    maxHp.RestoreRaw(zero);
    fp.RestoreRaw(zero);
    maxFp.RestoreRaw(zero);
    value58.RestoreRaw(zero);
    value68.RestoreRaw(zero);
    values78.fill(0);
    valuesB0.fill(0);
    valueB8 = 0;
    valuesBC.fill(0);
    valuesD4.fill(0);
    valuesE4.fill(0);
    valueF4 = 0;
    valueF8 = 0;
    valueFC = 0;
    titleIndex100 = 0;
    value104 = 0;
    name.clear();
    ownTitle.clear();
    text12A.clear();
    text14B.clear();
    value16C = 0;
    walkSpeed = 0;
    value174 = 0;
    imageNo = 0;
    value17C = 0;
    objectIndex = 0;
    direction = 0;
    value188 = 0;
    flags18A = 0;
    flags18C = 0;
    value190 = 0;
    options194 = 0;
    value1A0 = 0;
    for (auto& item : items) { item = {}; }
    action = nullptr;
    text15BB8.clear();
    value15BCC = 0;
    values15BD0.fill(0);
}

// 原宠物表、索引对和两独立标量均为PE虚拟零区；构造由LegacyMouse按CRT顺序接入。
void InitializePetRuntimeStorage(session::ClientSession& session)
{
    auto& records = session.WorldScene().petRecords;
    if (records == nullptr) {
        records = std::make_unique<std::array<PetRuntimeRecord, 5>>();
    }
}

void PetRuntimeRecord::ClearRaw() noexcept
{
    used = 0;
    value02 = 0;
    value04 = 0;
    bytes06.fill(0);
    value08 = 0;
    for (platform::LegacyCryptInt& value : values0C) {
        value.RestoreRaw(platform::LegacyCryptInt::RawPayload{});
    }
    lvFlag6C = 0;
    values70.fill(0);
    techniquesD8.fill({});
    techniquePairs650.fill({});
    imageNo6A0 = 0;
    value6A4 = 0;
    bytes6A8.fill(0);
    flags6AA = 0;
    name6AC.clear();
    name6BD.clear();
    bytes6CE.fill(0);
    value6D0 = 0;
    follow6D4 = 0;
    values6D8.fill(0);
    for (auto& item : items6E4) { item = {}; }
    updated510C = 0;
    bytes510D.fill(0);
}

} // namespace cg::world

namespace cg::world {

const AlbumRecord* GetSelectedAlbumRecords(session::ClientSession& session)
{
    const std::int16_t selected = session.Connection().LoginRequests().selectedCharacterIndex;
    return AlbumRecordAt(session, 0, selected);
}

const std::wstring& ClearAlbumNewFlagAndGetName(session::ClientSession& session, const std::int16_t selected, const std::int32_t index)
{
    AlbumRecord* const record = AlbumRecordAt(session, index, selected);
    record->fresh = 0;
    return record->name;
}

// 原[5186A0,518774)：ANP01按完整快照及控制字节提供codec容量；短写不关闭文件。
void SaveAlbumData_5186A0(session::ClientSession& session)
{
    const auto* const directory = login::detail::ReadSelectedSavedDirectory(session);
    if (directory[0] == L'\0') return;
    auto* const encoded = static_cast<std::uint8_t*>(
        std::malloc(0x78018));
    const auto path = std::format(L"{}\\album.dat", directory);
    std::FILE* const stream =
        _wfopen(path.c_str(), L"wb");
    if (stream == nullptr) {
        std::free(encoded);
        return;
    }
    auto snapshot = std::make_unique<AlbumDiskStorage>();
    EncodeAlbumStorage(session, *snapshot);
    std::int32_t encodedBytes;
    login::detail::EncodeLegacyBytes_52D310(
        reinterpret_cast<std::uint8_t*>(snapshot.get()), 0x3C00C, 0, encoded, &encodedBytes,
        static_cast<std::int32_t>(sizeof(*snapshot) + 1));
    const std::uint32_t count = static_cast<std::uint32_t>(encodedBytes);
    const std::uint32_t written =
        static_cast<std::uint32_t>(std::fwrite(encoded, 1, static_cast<std::uint32_t>(count), stream));
    // 原51873D在写后重新读取编码长度，再以U32比较。
    const std::uint32_t expectedCount = static_cast<std::uint32_t>(encodedBytes);
    if (written < expectedCount) {
        std::free(encoded);
        return;
    }
    static_cast<void>(std::fclose(stream));
    std::free(encoded);
}

// 原[518BE0,518C12)：固定当前角色，清版本和整组记录后保存。
void ClearCurrentCharacterAlbum_518BE0(session::ClientSession& session)
{
    ResetAlbumSynchronization(session);
    const std::int16_t selected = session.Connection().LoginRequests().selectedCharacterIndex;
    session.WorldScene().album.data->storage.versions[selected] = 0;
    std::fill_n(AlbumRecordAt(session, 0, selected), 960, AlbumRecord{});
    SaveAlbumData_5186A0(session);
}

// 原[50E5B0,50E5C3)：ABS01将回调连接一并交给图鉴分批同步。
void HandleAlbumEntryMaskReply_50E5B0(cg::network::CgConnection& connection,
    const std::int32_t version, const char* const payload)
{
    detail::SynchronizeAlbumEntryMask_518A40(connection, version, payload);
}

// 原[50E5D0,50E62E)：保留原记录更新；ABS01在更新后按编号确认本批回复。
void HandleAlbumEntryReply_50E5D0(cg::network::CgConnection& connection, const std::int32_t number, const std::int32_t imageNo,
    const std::int32_t mark1, const std::int32_t mark2, const std::int32_t tribe,
    const std::int32_t value0C, const std::int32_t value10, const std::int32_t value14,
    const std::int32_t value18, const std::int32_t value1C, const std::int32_t value20,
    const std::int32_t value24, const std::int32_t value28, const std::int32_t value2C,
    const std::int32_t value30, char* const text, const char* const name)
{
    const auto generation = connection.Owner().WorldScene().album.data->synchronization.generation;
    detail::UpdateAlbumEntry_518870(connection, number, imageNo, mark1, mark2, tribe, value0C, value10, value14,
        value18, value1C, value20, value24, value28, value2C, value30, text, name);
    auto& sync = connection.Owner().WorldScene().album.data->synchronization;
    if (sync.generation != generation || sync.connection == nullptr) {
        return;
    }
    if (sync.connection != &connection || sync.connectionId != connection.Id()
        || sync.selected != connection.LoginRequests().selectedCharacterIndex || !connection.IoEnabled()) {
        ResetAlbumSynchronization(connection.Owner());
        return;
    }
    const auto entry = std::find(sync.waiting.begin(), sync.waiting.end(), number);
    if (entry == sync.waiting.end()) {
        return; // 重复回复及本批之外的编号不推进请求。
    }
    sync.waiting.erase(entry);
    if (!sync.waiting.empty()) {
        return;
    }
    if (sync.deferredMask) {
        auto deferred = std::move(*sync.deferredMask);
        ResetAlbumSynchronization(connection.Owner());
        detail::SynchronizeAlbumEntryMask_518A40(connection, deferred.first, deferred.second.c_str());
        return;
    }
    detail::SendNextAlbumBatch(connection);
}

// 原函数：0x0046E480。
void DrawPendingMapEffects_46E480(session::ClientSession& session, const bool submitPixels)
{
    if (session.WorldScene().mapEffects.scene.valueC8A73C != 0) {
        if (submitPixels) {
            static_cast<void>(render::DrawMapEffects_453580(session));
        }
        session.WorldScene().mapEffects.scene.valueC8A73C = 0;
    }
}

// 原函数：0x00476680。
void DrawChatRangeOverlay_476680(session::ClientSession& session)
{
    auto& chatDisplay = session.WorldScene().chatDisplay;
    cg::yobi::YobiAction* const action = session.WorldScene().player->action;
    if (action == nullptr) {
        return;
    }

    std::int32_t radius = chatDisplay.range;
    std::int32_t x = cg::yobi::GetYobiActionField30(action) - radius * 64;
    std::int32_t y = cg::yobi::GetYobiActionField34(action);
    const auto countdown = std::bit_cast<std::int32_t>(chatDisplay.rangeOverlayFrames);
    x -= 31;
    y -= 23;
    if (countdown > 0) {
        std::int32_t sideCount = radius * 2 + 1;
        if (sideCount > 0) {
            std::int32_t rowX = x;
            std::int32_t rowY = y;
            std::int32_t row = 0;
            do {
                std::int32_t column = 0;
                if (sideCount > 0) {
                    do {
                        static_cast<void>(render::QueueGraphicWithResourceOffset_521C80(x, y, 100, 3, 0, nullptr));
                        radius = chatDisplay.range;
                        ++column;
                        x += 32;
                        sideCount = radius * 2 + 1;
                        y -= 24;
                    } while (column < sideCount);
                }
                ++row;
                sideCount = radius * 2 + 1;
                x = rowX + 32;
                y = rowY + 24;
                rowX = x;
                rowY = y;
            } while (row < sideCount);
        }
    }

    // 原尾部先发布递减值，再按符号位决定是否写零。
    const std::uint32_t remaining = chatDisplay.rangeOverlayFrames - 1u;
    chatDisplay.rangeOverlayFrames = remaining;
    if (std::bit_cast<std::int32_t>(remaining) < 0) {
        chatDisplay.rangeOverlayFrames = 0;
    }
}

// 原函数：0x0050A3E0。
void HandlePartyMemberReply_50A3E0(cg::network::CgConnection& connection, const std::int32_t index, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0
        || index < 0
        || static_cast<std::size_t>(index) >= connection.Owner().WorldScene().petMapSlots.size()) {
        return;
    }
    const std::uint32_t mask = static_cast<std::uint32_t>(
        network::ParseDelimitedBase62_52D0D0(payload, '|', 1));
    auto& slot = connection.Owner().WorldScene().petMapSlots[static_cast<std::size_t>(index)];
    if (mask == 0) {
        if (slot.flags != 0) {
            const std::uint32_t objectIndex = slot.objectIndex;
            if (objectIndex != connection.Owner().WorldScene().player->objectIndex) {
                cg::yobi::YobiAction* const action =
                    FindObjectYobi_4462B0(connection.Owner(), std::bit_cast<std::int32_t>(objectIndex));
                if (action != nullptr) {
                    detail::ClearWorldActorPartyMembership_442C70(action);
                }
            }
        }
        std::int32_t x = -1;
        std::int32_t y = -1;
        cg::yobi::YobiAction* const targetAction = slot.action;
        if (targetAction != nullptr) {
            cg::yobi::ReadMapActorTarget(targetAction, slot.action, &x, &y);
        }
        slot.flags = 0;
        slot.action = nullptr;
        std::int32_t count = 0;
        std::int32_t next = -1;
        for (std::int32_t i = 0; i < 5; ++i) {
            if (connection.Owner().WorldScene().petMapSlots[static_cast<std::size_t>(i)].flags != 0) {
                ++count;
                if (next == -1 && i > index) {
                    next = i;
                }
            }
        }
        if (count <= 1) {
            connection.Owner().WorldScene().partyActive = 0;
            static_cast<void>(detail::ClearPartyMembershipState_51B080(connection.Owner()));
            return;
        }
        if (next >= 0 && (x >= 0 || y >= 0)) {
            detail::PropagatePartyFollowerPath_46AFE0(connection.Owner(), next, x, y);
        }
        return;
    }

    connection.Owner().WorldScene().partyActive = 1;
    slot.flags = 1;
    std::int32_t field = 2;
    if ((mask & 3u) != 0) {
        slot.objectIndex = static_cast<std::uint32_t>(
            network::ParseDelimitedInteger_52CFA0(payload, '|', field));
        ++field;
    }
    if ((mask & 5u) != 0) {
        slot.level08 = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        ++field;
    }
    if ((mask & 9u) != 0) {
        slot.value10 = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        ++field;
    }
    if ((mask & 0x11u) != 0) {
        slot.value0C = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        ++field;
    }
    if ((mask & 0x21u) != 0) {
        slot.value14 = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        ++field;
    }
    if ((mask & 0x41u) != 0) {
        char name[256];
        network::ExtractDelimitedField_52CED0(payload, '|', field, 255, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        slot.name18 = cg::text::FromGbkWide(std::strlen(name) <= 16 ? name : kUnknownText554590);
    }
    const std::uint32_t objectIndex = slot.objectIndex;
    if (objectIndex != connection.Owner().WorldScene().player->objectIndex) {
        cg::yobi::YobiAction* const action =
            FindObjectYobi_4462B0(connection.Owner(), std::bit_cast<std::int32_t>(objectIndex));
        if (action != nullptr) {
            slot.action = action;
            detail::MarkWorldActorAsPartyMember_442C40(action);
            if (index == 0) {
                detail::MarkWorldActorAsPartyLeader_442BD0(action);
            }
        } else {
            slot.action = nullptr;
        }
    } else {
        slot.action = connection.Owner().WorldScene().player->action;
        detail::MarkPlayerAsPartyMember_51A5E0(connection.Owner());
        if (index == 0) {
            detail::MarkPlayerAsPartyLeader_51A5A0(connection.Owner());
        }
    }
}

// 原函数：0x0050B380。
void HandleMapObjectListReply_50B380(cg::network::CgConnection& connection, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (ReadRippleGateOnce(connection.Owner()) != 0) {
        return;
    }

    char row[2048];
    char field[2048];
    char name[256];
    char titles[256];
    char extraText[256];
    char label[1024];
    for (std::int32_t rowIndex = 1;; ++rowIndex) {
        const std::int32_t status = network::ExtractDelimitedField_52CED0(
            payload, '\t', rowIndex, 2047, row);
        if (std::strlen(row) == 0 && status == 1) {
            return;
        }
        network::ExtractDelimitedField_52CED0(row, '|', 11, 2047, field);
        if (std::strlen(field) != 0) {
            const std::int32_t type =
                network::ParseDelimitedInteger_52CFA0(row, '|', 1);
            network::ExtractDelimitedField_52CED0(row, '|', 2, 2047, field);
            const std::int32_t objectIndex = network::Base62Decode_52D050(field);
            network::ExtractDelimitedField_52CED0(row, '|', 3, 2047, field);
            const std::int32_t x = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 4, 2047, field);
            const std::int32_t y = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 5, 2047, field);
            const std::int32_t direction = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 6, 2047, field);
            const std::int32_t imageNo = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 7, 2047, field);
            const std::int32_t level = std::atoi(field);
            const std::int32_t value40 =
                network::ParseDelimitedInteger_52CFA0(row, '|', 8);
            network::ExtractDelimitedField_52CED0(row, '|', 9, 255, name);
            input::UnescapeLegacyTextAndNotify_52D2F0(name);
            network::ExtractDelimitedField_52CED0(row, '|', 10, 255, titles);
            input::UnescapeLegacyText_52D150(titles);
            network::ExtractDelimitedField_52CED0(row, '|', 11, 2047, field);
            const std::int32_t flag1 = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 12, 2047, field);
            const std::int32_t flag2 = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 13, 2047, field);
            static_cast<void>(std::atoi(field));
            network::ExtractDelimitedField_52CED0(row, '|', 14, 255, extraText);
            input::UnescapeLegacyTextAndNotify_52D2F0(extraText);
            network::ExtractDelimitedField_52CED0(row, '|', 15, 2047, field);
            const std::int32_t mode = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 16, 2047, field);
            const std::int32_t attachmentImage = std::atoi(field);

            cg::yobi::YobiAction* object;
            if (static_cast<std::uint32_t>(objectIndex) == connection.Owner().WorldScene().player->objectIndex) {
                const std::int32_t mappedImage =
                    character_select::ResolveCharacterImageForVersion(connection.Owner(), imageNo);
                if (connection.Owner().WorldScene().player->direction < 0) {
                    connection.Owner().WorldScene().player->direction = direction;
                }
                if (connection.Owner().WorldScene().player->action == nullptr) {
                    detail::CreateOrUpdatePlayerMapActor_519CD0(connection.Owner(), mappedImage, x, y, direction);
                    detail::CopyPlayerIdentityToMapAction_51A4B0(connection.Owner());
                } else {
                    detail::SetPlayerMapAppearance_519E50(connection.Owner(), mappedImage, connection.Owner().WorldScene().player->direction);
                }
                object = connection.Owner().WorldScene().player->action;
                cg::yobi::UpdateMapActorMode(
                    connection.Owner().WorldScene().player->action, mode, attachmentImage);
                if (mode == cg::yobi::OverheadMarkerMode_CustomImageKeepMarkerFlag) {
                    if ((connection.Owner().WorldScene().player->flags18A & 0x200u) == 0) {
                        connection.Owner().WorldScene().player->flags18A |= 0x100u;
                    }
                } else if (static_cast<std::uint8_t>(connection.Owner().WorldScene().player->flags18C) == 0) {
                    connection.Owner().WorldScene().player->flags18A &= 0xFEFFu;
                }
                connection.Owner().WorldScene().worldEntryRepliesPendingMask &= 0xFDu;
                static_cast<void>(detail::UpdatePlayerMapWindow_468200(connection.Owner()));
                std::array<std::wstring, 4> titleTexts;
                for (std::size_t i = 0; i < titleTexts.size(); ++i) {
                    char titleBytes[256]{};
                    network::ExtractDelimitedField_52CED0(titles, '|', static_cast<std::int32_t>(i + 1), 255, titleBytes);
                    input::UnescapeLegacyText_52D150(titleBytes);
                    titleTexts[i] = cg::text::FromGbkWide(titleBytes);
                }
                detail::SetPlayerMapIdentity_51A090(connection.Owner(), cg::text::FromGbkWide(name), titleTexts, level, value40, flag1, flag2);
                if ((connection.Owner().WorldScene().player->flags18A & 0x100u) != 0
                    && connection.Owner().WorldScene().petMapSlots[0].flags != 0) {
                    connection.Owner().WorldScene().petMapSlots[0].level08 = connection.Owner().WorldScene().player->level;
                    connection.Owner().WorldScene().petMapSlots[0].name18 = connection.Owner().WorldScene().player->name;
                }
                for (std::size_t i = 0; i < connection.Owner().WorldScene().petMapSlots.size(); ++i) {
                    auto& slot = connection.Owner().WorldScene().petMapSlots[i];
                    if (slot.flags != 0
                        && slot.objectIndex == static_cast<std::uint32_t>(objectIndex)) {
                        slot.action = connection.Owner().WorldScene().player->action;
                        detail::MarkPlayerAsPartyMember_51A5E0(connection.Owner());
                        if (i == 0) {
                            detail::MarkPlayerAsPartyLeader_51A5A0(connection.Owner());
                        }
                        break;
                    }
                }
            } else {
                const std::int32_t mappedImage =
                    character_select::ResolveCharacterImageForVersion(connection.Owner(), imageNo);
                detail::UpsertWorldActor_445350(
                    connection.Owner(), objectIndex, mappedImage, x, y, direction, name, titles,
                    extraText, level, value40, flag1, flag2, type);
                object = FindObjectYobi_4462B0(connection.Owner(), objectIndex);
                if (object != nullptr) {
                    cg::yobi::UpdateMapActorMode(object, mode, attachmentImage);
                    if (mode == cg::yobi::OverheadMarkerMode_CustomImageKeepMarkerFlag) {
                        detail::EnableWorldActorModeMarker_449C90(object);
                    } else {
                        detail::ClearWorldActorModeMarkerUnlessLeader_449CC0(object);
                    }
                    for (std::size_t i = 0; i < connection.Owner().WorldScene().petMapSlots.size(); ++i) {
                        auto& slot = connection.Owner().WorldScene().petMapSlots[i];
                        if (slot.flags != 0
                            && slot.objectIndex == static_cast<std::uint32_t>(objectIndex)) {
                            slot.action = object;
                            detail::MarkWorldActorAsPartyMember_442C40(object);
                            if (i == 0) {
                                detail::MarkWorldActorAsPartyLeader_442BD0(object);
                            }
                            break;
                        }
                    }
                }
            }
            cg::yobi::ApplyMapActorReplyAttachments(object, row);
            continue;
        }

        network::ExtractDelimitedField_52CED0(row, '|', 6, 2047, field);
        if (std::strlen(field) != 0) {
            network::ExtractDelimitedField_52CED0(row, '|', 1, 2047, field);
            const std::int32_t objectIndex = network::Base62Decode_52D050(field);
            network::ExtractDelimitedField_52CED0(row, '|', 2, 2047, field);
            const std::int32_t x = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 3, 2047, field);
            const std::int32_t y = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 4, 2047, field);
            const std::int32_t imageNo = std::atoi(field);
            const std::int32_t value48 =
                network::ParseDelimitedInteger_52CFA0(row, '|', 5);
            network::ExtractDelimitedField_52CED0(row, '|', 6, 1023, label);
            input::UnescapeLegacyTextAndNotify_52D2F0(label);
            const std::int32_t value50 =
                network::ParseDelimitedInteger_52CFA0(row, '|', 7);
            detail::UpsertGroundItemObject_445D20(connection.Owner(), objectIndex, imageNo, x, y, 0, value48, label, value50);
            continue;
        }

        network::ExtractDelimitedField_52CED0(row, '|', 4, 2047, field);
        if (std::strlen(field) != 0) {
            network::ExtractDelimitedField_52CED0(row, '|', 1, 2047, field);
            const std::int32_t objectIndex = network::Base62Decode_52D050(field);
            network::ExtractDelimitedField_52CED0(row, '|', 2, 2047, field);
            const std::int32_t x = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 3, 2047, field);
            const std::int32_t y = std::atoi(field);
            network::ExtractDelimitedField_52CED0(row, '|', 4, 2047, field);
            const std::int32_t count = std::atoi(field);
            const std::wstring moneyLabel = std::format(L"{} 金币", count);
            std::int32_t imageNo;
            if (count < 50) {
                imageNo = 0x6B08;
            } else if (count < 100) {
                imageNo = 0x6B09;
            } else if (count < 1000) {
                imageNo = 0x6B0A;
            } else if (count < 5000) {
                imageNo = 0x6B0B;
            } else if (count < 10000) {
                imageNo = 0x6B0C;
            } else if (count < 50000) {
                imageNo = 0x6B0D;
            } else if (count < 100000) {
                imageNo = 0x6B0E;
            } else if (count < 500000) {
                imageNo = 0x6B0F;
            } else if (count < 1000000) {
                imageNo = 0x6B10;
            } else {
                imageNo = 0x6B11;
            }
            detail::UpsertGroundGoldObject_445F40(connection.Owner(), objectIndex, imageNo, x, y, 0, count, moneyLabel);
        }
    }
}

// 原函数：0x0050BCD0。
void HandleWorldActorActionsReply_50BCD0(cg::network::CgConnection& networkConnection, const char* const payload)
{
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (ReadRippleGateOnce(networkConnection.Owner()) != 0) {
        return;
    }
    char row[2048];
    char field[2048];
    // 保留原4096项去重门槛，实际存储也按项数分配，避免把字节数当成项数。
    std::array<std::int32_t, 0x1000> missing;
    std::int32_t missingCount = 0;
    std::int32_t* missingCursor = missing.data();
    for (std::int32_t rowIndex = 1;; ++rowIndex) {
        network::ExtractDelimitedField_52CED0(payload, ',', rowIndex, 2047, row);
        if (std::strlen(row) == 0) {
            return;
        }
        network::ExtractDelimitedField_52CED0(row, '|', 1, 2047, field);
        const std::int32_t objectIndex = network::Base62Decode_52D050(field);
        const std::int32_t x = network::ParseDelimitedInteger_52CFA0(row, '|', 2);
        const std::int32_t y = network::ParseDelimitedInteger_52CFA0(row, '|', 3);
        const std::int32_t characterAction = network::ParseDelimitedInteger_52CFA0(row, '|', 4);
        const std::int32_t direction = network::ParseDelimitedInteger_52CFA0(row, '|', 5);
        if (cg::yobi::HandleMapObservationActionReply_440920(networkConnection.Owner(), objectIndex, x, y, direction, characterAction, row) != 0) {
            continue;
        }
        const std::int32_t option1 = network::ParseDelimitedInteger_52CFA0(row, '|', 6);
        const std::int32_t option2 = network::ParseDelimitedInteger_52CFA0(row, '|', 7);
        const std::int32_t option3 = network::ParseDelimitedInteger_52CFA0(row, '|', 8);
        const std::int32_t option4 = network::ParseDelimitedInteger_52CFA0(row, '|', 9);
        if (networkConnection.Owner().WorldScene().player->objectIndex == static_cast<std::uint32_t>(objectIndex)) {
            cg::yobi::YobiAction* const player = networkConnection.Owner().WorldScene().player->action;
            if (player != nullptr && cg::yobi::GetYobiActionField2A8(player) != 0) {
                detail::ApplyPlayerActionCommand_51A840(networkConnection.Owner(), x, y, direction, characterAction, option1, option2, option3, option4);
            }
            continue;
        }
        cg::yobi::YobiAction* const action = FindObjectYobi_4462B0(networkConnection.Owner(), objectIndex);
        if (action != nullptr) {
            detail::ApplyWorldActorActionCommand_444410(action, x, y, direction, characterAction, option1, option2, option3, option4);
            continue;
        }
        std::int32_t index = 0;
        for (; index < missingCount; ++index) {
            if (missing[index] == objectIndex) {
                break;
            }
        }
        if (index == missingCount && static_cast<std::size_t>(missingCount) < missing.size()) {
            ++missingCount;
            *missingCursor = objectIndex;
            ++missingCursor;
        }
    }
}

// 原函数：0x00472F40。
network::SendResult ToggleDuelPermission_472F40(session::ClientSession& session)
{
    return detail::TogglePlayerOptionAndSend(session, 0x04);
}

std::uint8_t ReadPlayerOptions194LowByte(session::ClientSession& session) noexcept
{
    return *reinterpret_cast<const unsigned char*>(&session.WorldScene().player->options194);
}

// 原函数：0x00472F70。
network::SendResult TogglePartyChat_472F70(session::ClientSession& session)
{
    return detail::TogglePlayerOptionAndSend(session, 0x08);
}

// 原函数：0x00472FA0。
network::SendResult TogglePartyJoinPermission_472FA0(session::ClientSession& session)
{
    return detail::TogglePlayerOptionAndSend(session, 0x01);
}

// 原函数：0x00472FD0。
network::SendResult ToggleContactCardExchangePermission_472FD0(session::ClientSession& session)
{
    return detail::TogglePlayerOptionAndSend(session, 0x10);
}

// 原函数：0x00473000。
network::SendResult ToggleTradePermission_473000(session::ClientSession& session)
{
    return detail::TogglePlayerOptionAndSend(session, 0x20);
}

// 原函数：0x00473030。
network::SendResult ToggleGuildInvitePermission_473030(session::ClientSession& session)
{
    return detail::TogglePlayerOptionAndSend(session, 0x40);
}

// 原函数：0x0050BFA0。
std::uint32_t HandlePlayerOptionsReply_50BFA0(cg::network::CgConnection& connection, const std::int32_t value)
{
    const std::uint32_t gate = connection.Owner().WorldScene().gameplayRepliesSuppressed;
    if (gate != 0) {
        return gate;
    }
    const std::uint32_t options = static_cast<std::uint32_t>(value) & 0xFFFDu;
    connection.Owner().WorldScene().player->options194 = static_cast<std::uint16_t>(options);
    return options;
}

// 原函数：0x0050BFC0。
std::uint16_t HandlePlayerBattleRowReply_50BFC0(cg::network::CgConnection& connection, const std::int32_t value)
{
    const auto low = static_cast<std::uint16_t>(value);
    connection.Owner().WorldScene().player->value1A0 = low;
    return low;
}

// 原函数：0x0050CF70。
std::int32_t HandlePetAttributePointsReply_50CF70(cg::network::CgConnection& connection, const std::int32_t index,
    const std::int32_t value)
{
    if (index < 0 || static_cast<std::size_t>(index) >= connection.Owner().WorldScene().petRecords->size()) {
        return index;
    }
    (*connection.Owner().WorldScene().petRecords)[index].lvFlag6C = value;
    return index;
}

// PTP01：原 [0x50C7A0,0x50C7E4)；首 ×5 后发布 mode，剩余缩放/单 tick 与完整 gate/tick 返回保。
std::uint32_t HandlePlayerTimerReply_50C7A0(cg::network::CgConnection& connection, const std::int32_t seconds,
    const std::int32_t mode)
{
    const std::uint32_t gate = connection.Owner().WorldScene().gameplayRepliesSuppressed;
    if (gate != 0) {
        return gate;
    }
    const std::int32_t duration = seconds < 0 ? 0 : seconds;
    const std::int32_t firstScale = duration * 5;
    connection.Owner().WorldScene().player->timerMode10 = mode;
    connection.Owner().WorldScene().player->timerRemaining0C = firstScale * 5 * 5 * 8;
    const std::uint64_t tick = platform::ReadTickCount64();
    connection.Owner().WorldScene().player->timerTick14 = tick;
    connection.Owner().UiFrame().inputState.chatLogSuppressed = 0;
    return static_cast<std::uint32_t>(tick);
}

// 原函数：0x0050CE10。
std::int32_t HandleSystemChatReply_50CE10(cg::network::CgConnection& connection, const char* const text)
{
    char source[2024];
    char command[512];
    std::strcpy(source, text);
    input::UnescapeLegacyTextAndNotify_52D2F0(source);
    if (std::strncmp(source, "@FIND_LV1", static_cast<std::uint32_t>(9)) == 0) {
        std::int32_t sound = 0;
        std::strncpy(command, source, static_cast<std::uint32_t>(sizeof(command)));
        std::sscanf(command, "@FIND_LV1@SE:%d", &sound);
        const char* const message = const_cast<char*>(std::strstr(command, "@MSG:"));
        std::strncpy(source, message + 5, static_cast<std::uint32_t>(sizeof(source)));
        static_cast<void>(audio::PlaySe_52C450(connection.Owner(), sound, 320));
    }
    AppendChatMessage_44B050(connection.Owner(), cg::text::FromGbkWide(source).c_str(), 4, 3);
    const std::int32_t soundEnabled = platform::gChatNotificationSoundEnabled_554644;
    if (soundEnabled != 0) {
        return audio::PlaySe_52C450(connection.Owner(), 74, 320);
    }
    return soundEnabled;
}

// 原函数：0x0050E1A0。
void HandleDirectionalMapEffectsReply_50E1A0(cg::network::CgConnection& connection, const std::int32_t mask,
    const std::int32_t value, const char* const /*unusedText*/)
{
    if (mask == 0) {
        connection.Owner().WorldScene().mapEffects.scene.valueC8A73E = 0;
        connection.Owner().WorldScene().mapEffects.scene.valueC8A744 &= 0xFFFF0000u;
        connection.Owner().WorldScene().mapEffects.scene.valueC8A74E = 0;
    } else {
        const auto low = static_cast<std::uint16_t>(value);
        if ((mask & 1) != 0) {
            connection.Owner().WorldScene().mapEffects.scene.valueC8A73E = low;
        }
        if ((mask & 2) != 0) {
            auto& effects = connection.Owner().WorldScene().mapEffects.scene.valueC8A744;
            effects = (effects & 0xFFFF0000u) | low;
        }
        if ((mask & 4) != 0) {
            connection.Owner().WorldScene().mapEffects.scene.valueC8A74E = low;
        }
    }
    detail::ConfigureDirectionalMapEffects_46E0D0(connection.Owner(), mask, value);
}

// 原函数：0x0050E650。
void HandleMapSceneEffectReply_50E650(cg::network::CgConnection& connection, const std::int32_t mode,
    const std::int32_t duration, const std::int32_t floor,
    const std::int32_t mapX, const std::int32_t mapY)
{
    cg::yobi::ConfigureMapSceneEffect_449700(connection.Owner(), mode, duration, floor, mapX, mapY);
}

// 原函数：0x0050E210。
std::int32_t HandleNotificationSoundReply_50E210(cg::network::CgConnection& connection, const std::int32_t value)
{
    const std::int32_t gate = std::bit_cast<std::int32_t>(connection.Owner().WorldScene().gameplayRepliesSuppressed);
    if (gate != 0) {
        return gate;
    }
    std::int32_t sound;
    switch (value) {
    case 0: sound = 0x47; break;
    case 1: sound = 0x48; break;
    case 2:
    case 4: sound = 0x44; break;
    case 3: sound = 0x45; break;
    case 5: sound = 0x41; break;
    case 6: sound = 0x42; break;
    case 7: sound = 0x43; break;
    case 8: sound = 0x49; break;
    default: return value;
    }
    return audio::PlaySe_52C450(connection.Owner(), sound, 320);
}

// CTS01：原两点选项低BYTE现场读取，计时/转义/六字段发送与原返回序保持。
// 原函数：0x0050C940。
std::int32_t SendPlayerChatInput_50C940(
    session::ClientSession& session, const input::InputContext* const context, const std::int32_t color)
{
    auto& chatDisplay = session.WorldScene().chatDisplay;
    if (script::LuaProcessWinMgrChatMessage(session, input::ContextText(*context)) == 1) {
        return 0;
    }
    auto& chat = session.WorldScene().chat;
    const std::int32_t sendColor = color == 4 ? 5 : color;
    const std::int32_t gate = chat.replyGate;
    const std::uint8_t disabled = chat.disabled;
    const bool restricted = disabled != 0
        || (gate == 0 && session.WorldScene().partyActive != 0
            && (ReadPlayerOptions194LowByte(session) & 8u) != 0);
    if (restricted) {
        const std::uint64_t tick = platform::ReadTickCount64();
        if (tick - chat.currentTick > 180000u) {
            chat.disabled = 0;
        } else if (chat.replyGate != 0 || session.WorldScene().partyActive == 0
                   || (ReadPlayerOptions194LowByte(session) & 8u) == 0) {
            AppendChatMessage_44B050(session, L"目前禁言中" /* 原常量参考：0x0058AFEC。 */, 4, 3);
            const std::int32_t sound = platform::gChatNotificationSoundEnabled_554644;
            if (sound != 0) {
                return audio::PlaySe_52C450(session, 74, 320);
            }
            return sound;
        }
    } else {
        chat.previousTick = chat.currentTick;
        const std::uint64_t tick = platform::ReadTickCount64();
        const std::uint64_t previous = chat.previousTick;
        chat.currentTick = tick;
        if (tick - previous < session.Connection().GameplaySettings().chatMinimumIntervalMs) {
            AppendChatMessage_44B050(session, L"重复发言，禁言三分钟" /* 原常量参考：0x0058B000。 */, 4, 3);
            std::int32_t result = platform::gChatNotificationSoundEnabled_554644;
            if (result != 0) {
                result = audio::PlaySe_52C450(session, 74, 320);
            }
            chat.disabled = 1;
            return result;
        }
    }
    // 原1024字节发送字段：P|占2字节，正文转义后按GBK检查，宽正文不限长。
    const std::wstring packet = L"P|" + input::EscapeInputText_52D2D0(context, 1022);
    const std::int32_t mode = platform::gChatTextSizeMode_73ECBC;
    const std::int32_t range = chatDisplay.range;
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    const auto networkSession = session.Connection().CaptureSession();
    return static_cast<std::int32_t>(session.Connection().SendChatMessage(
        x, y, packet, sendColor, range, mode));
}

// 原函数：0x0050CAE0。
void HandlePlayerChatReply_50CAE0(cg::network::CgConnection& networkConnection, const std::int32_t objectIndex,
    const char* const payload, const std::int32_t color, const std::int32_t font)
{
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    char kind[2];
    network::ExtractDelimitedField_52CED0(payload, '|', 1, 1, kind);
    if (kind[0] != 'P') {
        return;
    }
    char source[2024];
    network::ExtractDelimitedField_52CED0(payload, '|', 2, 2023, source);
    input::UnescapeLegacyTextAndNotify_52D2F0(source);
    const std::wstring snapshot = cg::text::FromGbkWide(source);
    std::int32_t drawColor = color;
    std::int32_t drawFont = font;
    if (networkConnection.Owner().UiFrame().inputState.chatLogSuppressed == 0) {
        std::wstring name;
        auto& chat = networkConnection.Owner().WorldScene().chat;
        chat.replyGate = 0;
        const std::size_t separator = snapshot.find(L": ");
        if (separator != std::wstring::npos) {
            name = snapshot.substr(0, separator);
        }
        if (name.starts_with(L"[MIC]")) {
            chat.replyGate = 1;
            name.erase(0, 5);
        } else if (name.starts_with(L"[GP]")) {
            name.erase(0, 4);
        }
        if (cg::world::blacklist::ContainsBlacklistRecord_4013D0(networkConnection.Owner(), name) != 0) {
            return;
        }
        if (color < 0) {
            drawColor = 0;
            drawFont = 1;
        }
        if (!snapshot.empty()) {
            AppendChatMessage_44B050(networkConnection.Owner(), snapshot, drawColor, drawFont);
        }
    }
    if (platform::gChatNotificationSoundEnabled_554644 != 0) {
        static_cast<void>(audio::PlaySe_52C450(networkConnection.Owner(), 74, 320));
    }
    if (objectIndex < 0) {
        return;
    }
    if (networkConnection.Owner().WorldScene().player->action != nullptr
        && networkConnection.Owner().WorldScene().player->objectIndex == static_cast<std::uint32_t>(objectIndex)) {
        detail::SetPlayerChatBubble_51A6A0(networkConnection.Owner(), 1000, snapshot, drawColor, drawFont);
    } else {
        cg::yobi::YobiAction* const action = FindObjectYobi_4462B0(networkConnection.Owner(), objectIndex);
        if (action != nullptr) {
            detail::SetWorldActorChatBubble_442DC0(action, 1000, snapshot, drawColor, drawFont);
        }
    }
}

// 原函数：0x0050D000。
void HandlePartyMembershipReply_50D000(cg::network::CgConnection& networkConnection, const std::int32_t first, const std::int32_t second)
{
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (first == 1) {
        if (second == 1) {
            detail::MarkPlayerAsPartyMember_51A5E0(networkConnection.Owner());
        }
    } else if (first == 0 && second == 1) {
        detail::ClearPlayerPartyMembership_51A5F0(networkConnection.Owner());
        networkConnection.Owner().WorldScene().partyActive = 0;
        static_cast<void>(detail::ClearPartyMembershipState_51B080(networkConnection.Owner()));
        const std::int32_t direction = std::bit_cast<std::int8_t>(
            static_cast<std::uint8_t>(networkConnection.Owner().WorldScene().player->direction));
        const std::int32_t y = static_cast<std::int32_t>(networkConnection.Owner().WorldScene().map.crypt->playerSnapshotY);
        const std::int32_t x = static_cast<std::int32_t>(networkConnection.Owner().WorldScene().map.crypt->playerSnapshotX);
        static_cast<void>(
            networkConnection.SendPlayerPositionAndDirection(x, y, direction));
    }
}

// MPR01：原509650完整444条；掩码推进及六CryptInt/RNG、先三临时值后发布、金额双尾门槛/名字长度和S32返回保。
std::int32_t HandlePlayerPrimaryStatsReply_509650(cg::network::CgConnection& connection, const char* const payload)
{
    const std::int32_t gate = std::bit_cast<std::int32_t>(connection.Owner().WorldScene().gameplayRepliesSuppressed);
    if (gate != 0) {
        return gate;
    }
    const auto flags = static_cast<std::uint32_t>(
        network::ParseDelimitedBase62_52D0D0(payload, '|', 1));
    std::int32_t field = 2;
    const auto parseCrypt = [&](platform::LegacyCryptInt* const target,
                                const std::uint32_t mask) {
        if ((flags & mask) != 0) {
            const std::int32_t parsed =
                network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            *target = static_cast<std::int32_t>(parsed);
            ++field;
        }
    };
    parseCrypt(&connection.Owner().WorldScene().player->hp, 0x3u);
    parseCrypt(&connection.Owner().WorldScene().player->maxHp, 0x5u);
    parseCrypt(&connection.Owner().WorldScene().player->fp, 0x9u);
    parseCrypt(&connection.Owner().WorldScene().player->maxFp, 0x11u);

    std::uint32_t bit = 0x20u;
    for (std::int32_t index = 0; index < 8; ++index) {
        if ((flags & (bit | 1u)) != 0) {
            connection.Owner().WorldScene().player->values78[index] =
                network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            ++field;
        }
        bit <<= 1;
    }
    parseCrypt(&connection.Owner().WorldScene().player->value58, 0x2001u);
    parseCrypt(&connection.Owner().WorldScene().player->value68, 0x4001u);

    const std::array<std::int32_t*, 12> targets {{
        &connection.Owner().WorldScene().player->level,
        &connection.Owner().WorldScene().player->values78[8], &connection.Owner().WorldScene().player->values78[9],
        &connection.Owner().WorldScene().player->values78[10], &connection.Owner().WorldScene().player->values78[11],
        &connection.Owner().WorldScene().player->values78[12], &connection.Owner().WorldScene().player->values78[13],
        &connection.Owner().WorldScene().player->valueB8,
        &connection.Owner().WorldScene().player->valuesE4[0], &connection.Owner().WorldScene().player->valuesE4[1],
        &connection.Owner().WorldScene().player->valuesE4[2], &connection.Owner().WorldScene().player->valuesE4[3],
    }};
    bit = 0x8000u;
    for (std::int32_t* const target : targets) {
        if ((flags & (bit | 1u)) != 0) {
            *target = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            ++field;
        }
        bit <<= 1;
    }
    const std::uint32_t tailGate = flags & 0x8000001u;
    if (tailGate != 0) {
        connection.Owner().WorldScene().player->valueFC =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        ++field;
    }
    if ((flags & 0x10000001u) != 0) {
        connection.Owner().WorldScene().player->titleIndex100 =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        ++field;
    }
    if ((flags & 0x20000001u) != 0) {
        char name[256];
        network::ExtractDelimitedField_52CED0(payload, '|', field, 255, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        if (std::strlen(name) <= 16) {
            connection.Owner().WorldScene().player->name = cg::text::FromGbkWide(name);
        }
        ++field;
    }
    if ((flags & 0x40000001u) != 0) {
        char title[256];
        network::ExtractDelimitedField_52CED0(payload, '|', field, 255, title);
        input::UnescapeLegacyTextAndNotify_52D2F0(title);
        if (std::strlen(title) <= 16) {
            connection.Owner().WorldScene().player->ownTitle = cg::text::FromGbkWide(title);
        }
        ++field;
    }
    if (tailGate != 0) {
        const std::int32_t result =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        connection.Owner().WorldScene().player->value15BCC = result;
        return result;
    }
    return 0;
}

// MPR01：原509BA0完整232条；附加属性按掩码顺序、W16 tribe/三S32金额上限及原步速修正/同action发布保。
void HandlePlayerSecondaryStatsReply_509BA0(cg::network::CgConnection& connection, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    const auto flags = static_cast<std::uint32_t>(
        network::ParseDelimitedBase62_52D0D0(payload, '|', 1));
    std::int32_t field = 2;
    const std::array<std::int32_t*, 12> firstTargets {{
        &connection.Owner().WorldScene().player->valuesD4[0], &connection.Owner().WorldScene().player->valuesD4[1],
        &connection.Owner().WorldScene().player->valuesD4[2], &connection.Owner().WorldScene().player->valuesD4[3],
        &connection.Owner().WorldScene().player->valuesBC[0], &connection.Owner().WorldScene().player->valuesBC[1],
        &connection.Owner().WorldScene().player->valuesBC[2], &connection.Owner().WorldScene().player->valuesBC[3],
        &connection.Owner().WorldScene().player->valuesBC[4], &connection.Owner().WorldScene().player->valuesBC[5],
        &connection.Owner().WorldScene().player->value104, &connection.Owner().WorldScene().player->valueF4,
    }};
    std::uint32_t bit = 2;
    for (std::int32_t* const target : firstTargets) {
        if ((flags & (bit | 1u)) != 0) {
            *target = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            ++field;
        }
        bit <<= 1;
    }
    if ((flags & 0x2001u) != 0) {
        connection.Owner().WorldScene().player->value00 = static_cast<std::uint16_t>(
            network::ParseDelimitedInteger_52CFA0(payload, '|', field));
        ++field;
    }
    const std::array<std::int32_t*, 4> middleTargets {{
        &connection.Owner().WorldScene().player->valueF8, &connection.Owner().WorldScene().player->value08,
        &connection.Owner().WorldScene().player->value17C, &connection.Owner().WorldScene().player->value16C,
    }};
    bit = 0x4000u;
    for (std::int32_t* const target : middleTargets) {
        if ((flags & (bit | 1u)) != 0) {
            *target = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            ++field;
        }
        bit <<= 1;
    }
    if ((flags & 0x40001u) != 0) {
        std::int32_t speed = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        connection.Owner().WorldScene().player->walkSpeed = speed;
        if (speed <= 0) {
            speed = 100;
            connection.Owner().WorldScene().player->walkSpeed = speed;
        }
        cg::yobi::YobiAction* const action = connection.Owner().WorldScene().player->action;
        if (action != nullptr) {
            cg::yobi::SetYobiWalkSpeed(action, speed);
        }
        ++field;
    }
    const std::array<std::int32_t*, 5> lastTargets {{
        &connection.Owner().WorldScene().player->valuesB0[0], &connection.Owner().WorldScene().player->valuesB0[1],
        &connection.Owner().WorldScene().player->values15BD0[0], &connection.Owner().WorldScene().player->values15BD0[1],
        &connection.Owner().WorldScene().player->values15BD0[2],
    }};
    bit = 0x80000u;
    for (std::int32_t* const target : lastTargets) {
        if ((flags & (bit | 1u)) != 0) {
            *target = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            ++field;
        }
        bit <<= 1;
    }
}

// 原函数：0x00509E30。
void HandlePlayerProfessionReply_509E30(cg::network::CgConnection& connection, const std::int32_t value, char* const text)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    connection.Owner().WorldScene().playerSkills.valueF633E8 =
        (connection.Owner().WorldScene().playerSkills.valueF633E8 & 0xFFFFFF00u) | static_cast<std::uint8_t>(value);
    input::UnescapeLegacyTextAndNotify_52D2F0(text);
    connection.Owner().WorldScene().playerSkills.jobName = cg::text::FromGbkWide(std::strlen(text) < 24 ? text : kUnknownText554590);
}

std::uint16_t ReadSkillPairUsed(session::ClientSession& session, const std::int8_t pairIndex)
{
    return pairIndex >= 0 && pairIndex < kSkillSlotCount ? session.WorldScene().playerSkills.pairs[pairIndex].used : 0;
}

// 原函数：0x00505040。
std::int32_t IsItemEligibleForDecoration_505040(session::ClientSession& session, const std::int32_t slot)
{
    const PlayerItemRecord* const item = &session.WorldScene().playerItems[slot];
    if (item->hasDescription == 0) {
        return 0;
    }
    const std::int32_t type = item->itemType;
    if (type == 38 || type == 25 || type == 39) {
        return 1;
    }
    if ((item->flags & 0x800u) == 0) {
        return 0;
    }
    return detail::HasSkillRecipeForItem_504F10(session, item->itemId, 0) != 0 ? 1 : 0;
}

// 原函数：0x005050B0。
std::int32_t IsItemEligibleForPetDecoration_5050B0(session::ClientSession& session, const std::int32_t slot)
{
    const PlayerItemRecord* const item = &session.WorldScene().playerItems[slot];
    if (item->hasDescription == 0) {
        return 0;
    }
    if (item->itemType == 80) {
        return 1;
    }
    if ((item->flags & 0x800u) == 0) {
        return 0;
    }
    return detail::HasSkillRecipeForItem_504F10(session, item->itemId, 1) != 0 ? 1 : 0;
}

// 原函数：0x00505110。
std::int32_t IsItemEligibleForRefining_505110(session::ClientSession& session, const std::int32_t slot)
{
    const PlayerItemRecord* const item = &session.WorldScene().playerItems[slot];
    if (item->hasDescription == 0) {
        return 0;
    }
    const std::int32_t type = item->itemType;
    if (!((type >= 0 && type < 23) || (type >= 56 && type < 66))) {
        return 0;
    }
    return (item->flags & 0x1000u) != 0 ? 1 : 0;
}

// 原函数：0x00509EB0。
void HandlePlayerSkillsReply_509EB0(cg::network::CgConnection& networkConnection, const char* const payload)
{
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    char name[256];
    std::int32_t field = 2;
    for (;;) {
        const std::int32_t index =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field - 1);
        const std::int32_t skillId =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        network::ExtractDelimitedField_52CED0(payload, '|', field + 1, 255, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        const std::int32_t level =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 2);
        const std::int32_t experience =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 3);
        const std::int32_t maxLevel =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 4);
        const std::int32_t nextExperience =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 5);
        const std::int32_t requiredSlots =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 6);
        const std::int32_t canRebirth =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 7);
        const std::int32_t fpReduce =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 8);
        const std::int32_t sequence =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 9);
        if (index < 0) {
            break;
        }

        if (index >= kSkillSlotCount) {
            field += 11;
            continue;
        }
        SkillRuntimeRecord& record = networkConnection.Owner().WorldScene().playerSkills.skills[index];
        if (std::strlen(name) == 0 && level < 0 && experience < 0) {
            record.name.clear();
            record.level = 0;
            record.experience = 0;
            record.techniques3C.fill({});
            detail::ResetSkillRecipeSlots_519950(networkConnection.Owner(), index);
        } else {
            record.name = cg::text::FromGbkWide(std::strlen(name) <= 24 ? name : kUnknownText554590);
            record.level = level;
            record.experience = experience;
            record.maxLevel = maxLevel;
            record.nextExperience = nextExperience;
            record.requiredSlots19[0] = static_cast<std::uint8_t>(requiredSlots);
            record.canRebirth = canRebirth;
            record.skillId = skillId;
            record.fpReduce = fpReduce;
            record.sequence = sequence;
            if (canRebirth == 1) {
                const std::uint8_t flag = ui::WindowRuntime_ReadObservationFlag(networkConnection.Owner());
                const auto networkSession = networkConnection.CaptureSession();
                const std::int32_t value = index + (flag != 0 ? 100 : 0);
                static_cast<void>(networkConnection.SendSkillRebirthSelection(value));
            }
        }
        field += 11;
    }
    detail::BuildSortedSkillDisplayEntries_518600(networkConnection.Owner().WorldScene().playerSkills.skills.data(), networkConnection.Owner().WorldScene().playerSkills.pairs.data(), kSkillSlotCount);
    networkConnection.Owner().WorldScene().skillReorderPending = 0;
}

// 原函数：0x0050A120。
void HandlePlayerSkillTechniquesReply_50A120(cg::network::CgConnection& connection, const std::int32_t skillIndex, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (skillIndex < 0 || skillIndex >= kSkillSlotCount) {
        return;
    }
    auto& techniques = connection.Owner().WorldScene().playerSkills.skills[skillIndex].techniques3C;
    techniques.fill({});
    SkillTechniqueRecord* target = techniques.data();
    char name[256];
    char description[256];
    std::int32_t field = 2;
    for (; target != techniques.data() + techniques.size();) {
        if (network::ExtractDelimitedField_52CED0(
                payload, '|', field - 1, 255, name) == 1) {
            return;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        network::ExtractDelimitedField_52CED0(payload, '|', field, 255, description);
        input::UnescapeLegacyTextAndNotify_52D2F0(description);
        const std::int32_t value7C =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 1);
        const std::int32_t value80 =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 2);
        const auto packed = static_cast<std::uint32_t>(
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 3));
        const std::int32_t value8C =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 4);
        if (std::strlen(name) == 0) {
            continue;
        }
        target->used88 = 1;
        target->name = cg::text::FromGbkWide(std::strlen(name) <= 24 ? name : kUnknownText554590);
        target->description = cg::text::FromGbkWide(std::strlen(description) <= 96 ? description : kUnknownText554590);
        target->value7C = value7C;
        target->value80 = value80;
        target->value90 = static_cast<std::int32_t>((packed >> 12) & 0xFu);
        target->value84 = static_cast<std::int32_t>(packed & 0xFFFu);
        target->value8C = value8C;
        field += 6;
        ++target;
    }
}

// 原函数：0x0050C580。
void HandleSkillRecipesReply_50C580(cg::network::CgConnection& networkConnection, const std::int32_t index, const char* const payload)
{
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0 || index < 0 || index >= kSkillSlotCount) {
        return;
    }
    SkillRuntimeRecord& record = networkConnection.Owner().WorldScene().playerSkills.skills[index];
    record.rebirthState4C48 = std::bit_cast<std::int8_t>(ui::WindowRuntime_ReadObservationFlag(networkConnection.Owner()));
    char name[256];
    char description[256];
    std::int32_t field = 1;
    for (SkillRecipeRecord& recipe : record.recipes8E8) {
        recipe.itemId = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
        recipe.level = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
        recipe.value10 = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
        network::ExtractDelimitedField_52CED0(payload, '|', field++, 255, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        if (std::strlen(name) <= 28) {
            recipe.name = cg::text::FromGbkWide(name);
        }
        network::ExtractDelimitedField_52CED0(payload, '|', field++, 255, description);
        input::UnescapeLegacyTextAndNotify_52D2F0(description);
        if (std::strlen(description) <= 56) {
            recipe.description = cg::text::FromGbkWide(description);
        }
        recipe.value04 = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
        recipe.value0C = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
        for (SkillRecipeItem& item : recipe.items6C) {
            item.itemId = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
            network::ExtractDelimitedField_52CED0(payload, '|', field++, 255, name);
            input::UnescapeLegacyTextAndNotify_52D2F0(name);
            if (std::strlen(name) <= 28) {
                item.name = cg::text::FromGbkWide(name);
            }
            item.count = network::ParseDelimitedInteger_52CFA0(payload, '|', field++);
        }
    }
}

// 原函数：0x0050BF20。
void HandleWorldObjectRemovalReply_50BF20(cg::network::CgConnection& connection, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    std::int32_t field = 1;
    std::int32_t objectIndex =
        network::ParseDelimitedBase62_52D0D0(payload, ',', field);
    while (objectIndex != -1) {
        RemoveWorldObject_4462E0(connection.Owner(), objectIndex);
        for (auto& slot : connection.Owner().WorldScene().petMapSlots) {
            if (slot.flags != 0
                && slot.objectIndex == static_cast<std::uint32_t>(objectIndex)) {
                slot.action = nullptr;
                break;
            }
        }
        ++field;
        objectIndex = network::ParseDelimitedBase62_52D0D0(payload, ',', field);
    }
}

// 原函数：0x0050BFD0。
void HandleFullPlayerInventoryReply_50BFD0(cg::network::CgConnection& connection, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    char name[256];
    char memo[256];
    char description[768];
    for (std::int32_t index = 0; index < 28; ++index) {
        static_cast<void>(ui::detail::WindowItem_CancelMatchingItemDrag(connection.Owner(), index));
        const std::int32_t nameField = 2 + index * 13;
        network::ExtractDelimitedField_52CED0(payload, '|', nameField, 255, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        if (std::strlen(name) == 0) {
            connection.Owner().WorldScene().playerItems[index].used = 0;
            connection.Owner().WorldScene().playerItems[index].name.clear();
        } else {
            detail::ApplyPlayerItemFields(connection.Owner(), index, nameField, payload, name, memo, description);
        }
        if (index >= 8) {
            ui::detail::WindowTrade_CopyOwnItem(connection.Owner(), 1, index - 8);
        }
    }
}

// 原函数：0x0050C260。
void HandlePlayerInventoryUpdatesReply_50C260(cg::network::CgConnection& connection, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    char name[256];
    char memo[256];
    char description[768];
    std::int32_t field = 1;
    std::int32_t index = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
    static_cast<void>(ui::detail::WindowItem_CancelMatchingItemDrag(connection.Owner(), index));
    std::int32_t status =
        network::ExtractDelimitedField_52CED0(payload, '|', field + 1, 255, name);
    while (status != 1) {
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        // 无效槽只跳过本条写入，仍按原字段步长读取后续条目。
        if (index >= 0 && static_cast<std::size_t>(index) < connection.Owner().WorldScene().playerItems.size()) {
            if (std::strlen(name) == 0) {
                connection.Owner().WorldScene().playerItems[index].used = 0;
            } else {
                detail::ApplyPlayerItemFields(connection.Owner(), index, field + 1, payload, name, memo, description);
            }
            if (index >= 8) {
                ui::detail::WindowTrade_CopyOwnItem(connection.Owner(), 1, index - 8);
                ui::detail::WindowTrade_CopyDisplayItems(connection.Owner(), 1, index - 8);
            }
        }
        field += 14;
        index = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        static_cast<void>(ui::detail::WindowItem_CancelMatchingItemDrag(connection.Owner(), index));
        status = network::ExtractDelimitedField_52CED0(payload, '|', field + 1, 255, name);
    }
}

// 原函数：0x0051B5F0。
std::int32_t CountInventoryItemQuantity_51B5F0(session::ClientSession& session, const std::int32_t itemId)
{
    std::int32_t count = 0;
    if (itemId <= 0) {
        return count;
    }
    for (const PlayerItemRecord* item = session.WorldScene().playerItems.data() + 8;
         item != session.WorldScene().playerItems.data() + session.WorldScene().playerItems.size(); ++item) {
        if (item != nullptr && item->used != 0 && item->itemId == itemId) {
            count += item->count;
        }
    }
    return count;
}

// 原函数：0x0050C900。
void HandleInventorySlotSwapReply_50C900(cg::network::CgConnection& connection, const std::int32_t first, const std::int32_t second)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0
        || first < 0 || second < 0
        || static_cast<std::size_t>(first) >= connection.Owner().WorldScene().playerItems.size()
        || static_cast<std::size_t>(second) >= connection.Owner().WorldScene().playerItems.size()) {
        return;
    }
    detail::SwapPlayerInventorySlots_51B530(connection.Owner(), first, second);
    static_cast<void>(ui::detail::WindowItem_CancelMatchingItemDrag(connection.Owner(), first));
    static_cast<void>(ui::detail::WindowItem_CancelMatchingItemDrag(connection.Owner(), second));
    ui::detail::WindowTrade_SwapRemoteItems(connection.Owner(), 1, first, second);
    ui::detail::WindowTrade_SwapDisplayItems(connection.Owner(), 1, first, second);
}

// 原函数：0x0051B630。
void SwapPlayerOrPetItemSlots_51B630(
    session::ClientSession& session,
    const std::int32_t firstGroup, const std::int32_t firstIndex,
    const std::int32_t secondGroup, const std::int32_t secondIndex)
{
    if (firstIndex < 0 || secondIndex < 0) {
        return;
    }
    PlayerItemRecord* firstBase = nullptr;
    PlayerItemRecord* secondBase = nullptr;
    if (firstGroup == 0) {
        if (firstIndex >= 28) {
            return;
        }
        firstBase = session.WorldScene().playerItems.data();
    } else if (firstGroup >= 1 && firstGroup <= 5) {
        if (firstIndex >= 6) {
            return;
        }
        firstBase = (*session.WorldScene().petRecords)[firstGroup - 1].items6E4.data();
    }
    if (secondGroup == 0) {
        if (secondIndex >= 28) {
            return;
        }
        secondBase = session.WorldScene().playerItems.data();
    } else if (secondGroup >= 1 && secondGroup <= 5) {
        if (secondIndex >= 6) {
            return;
        }
        secondBase = (*session.WorldScene().petRecords)[secondGroup - 1].items6E4.data();
    }
    if (firstBase == nullptr || secondBase == nullptr) {
        return;
    }
    PlayerItemRecord* const first = firstBase + firstIndex;
    PlayerItemRecord* const second = secondBase + secondIndex;
    const PlayerItemRecord temporary = *first;
    *first = *second;
    *second = temporary;
}

// 原函数：0x0052E180。
std::int32_t HasPetTechnique_52E180(session::ClientSession& session, const std::int32_t index, const std::int32_t techniqueId)
{
    if (index < 0 || index >= 5) {
        return 0;
    }
    const PetRuntimeRecord& pet = (*session.WorldScene().petRecords)[index];
    if (pet.used == 0) {
        return 0;
    }
    for (const detail::PetTechniqueRecord& technique : pet.techniquesD8) {
        if (technique.used != 0 && technique.techniqueId == techniqueId) {
            return 1;
        }
    }
    return 0;
}

// 原函数：0x0052E1D0。
std::int32_t HasPetMailTechnique_52E1D0(session::ClientSession& session, const std::int32_t index)
{
    if (HasPetTechnique_52E180(session, index, 0x22C4) != 0) {
        return 1;
    }
    if (HasPetTechnique_52E180(session, index, 0x22C5) != 0) {
        return 1;
    }
    if (HasPetTechnique_52E180(session, index, 0x22C6) != 0) {
        return 1;
    }
    return HasPetTechnique_52E180(session, index, 0x22C7) != 0 ? 1 : 0;
}

// 原函数：0x00510150。
void HandlePetInventoryUpdatesReply_510150(cg::network::CgConnection& connection, const std::int32_t petIndex, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0 || petIndex < 0 || petIndex >= 5) {
        return;
    }
    char name[256];
    char memo[256];
    char description[768];
    std::int32_t field = 1;
    std::int32_t index = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
    while (index >= 0 && index < 6) {
        if (network::ExtractDelimitedField_52CED0(
                payload, '|', field + 1, 255, name) == 1) {
            return;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        PlayerItemRecord& record = (*connection.Owner().WorldScene().petRecords)[petIndex].items6E4[index];
        if (std::strlen(name) == 0) {
            record.used = 0;
            record.name.clear();
        } else {
            record.used = 1;
            if (std::strlen(name) <= 28) {
                record.name = cg::text::FromGbkWide(name);
            }
            const std::int32_t color =
                network::ParseDelimitedInteger_52CFA0(payload, '|', field + 2);
            record.color = color;
            if (color < 0) {
                record.color = 0;
            }
            network::ExtractDelimitedField_52CED0(
                payload, '|', field + 3, 767, description);
            input::UnescapeLegacyTextAndNotify_52D2F0(description);
            detail::SetPetItemDescription_519770(connection.Owner(), petIndex, index, description);
            record.hasDescription = !record.description[0].empty() ? 1 : 0;
            record.imageNo = network::ParseDelimitedInteger_52CFA0(payload, '|', field + 4);
            record.canUseInField = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field + 5));
            record.battleUseFlag = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field + 6));
            record.target = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field + 7));
            // 原510362再次传field+4，不能按玩家物品协议改成field+8或复用图号。
            record.level = network::ParseDelimitedInteger_52CFA0(payload, '|', field + 4);
            record.flags = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field + 9));
            record.itemId = network::ParseDelimitedInteger_52CFA0(payload, '|', field + 10);
            record.itemType = network::ParseDelimitedInteger_52CFA0(payload, '|', field + 11);
            record.count = network::ParseDelimitedInteger_52CFA0(payload, '|', field + 12);
            network::ExtractDelimitedField_52CED0(payload, '|', field + 13, 255, memo);
            input::UnescapeLegacyTextAndNotify_52D2F0(memo);
            if (std::strlen(memo) <= 16) {
                record.memo = cg::text::FromGbkWide(memo);
            }
        }
        field += 14;
        index = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
    }
}

// 原函数：0x0050A6B0。
void HandlePetPrimaryStatsReply_50A6B0(cg::network::CgConnection& connection, const std::int32_t index, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0 || index < 0 || index >= 5) {
        return;
    }
    const auto flags = static_cast<std::uint32_t>(
        network::ParseDelimitedBase62_52D0D0(payload, '|', 1));
    PetRuntimeRecord& record = (*connection.Owner().WorldScene().petRecords)[index];
    std::int32_t field = 2;
    if (flags == 0) {
        record.ClearRaw();
    } else {
        record.used = 1;
        if ((flags & 0x3u) != 0) {
            const std::int32_t imageNo =
                network::ParseDelimitedInteger_52CFA0(payload, '|', field);
            record.imageNo6A0 = character_select::ResolveCharacterImageForVersion(connection.Owner(), imageNo);
            ++field;
        }
        if ((flags & 0x5u) != 0) {
            record.value04 = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field));
            ++field;
        }
        std::uint32_t bit = 0x8u;
        for (platform::LegacyCryptInt& value : record.values0C) {
            if ((flags & (bit | 1u)) != 0) {
                const std::int32_t parsed =
                    network::ParseDelimitedInteger_52CFA0(payload, '|', field);
                value = static_cast<std::int32_t>(parsed);
                ++field;
            }
            bit <<= 1;
        }

        // 掩码201..100001按原顺序映射，不将两条协议的数值列混用。
        const std::array<std::int32_t*, 12> targets {{
            &record.value08,
            &record.values70[5], &record.values70[6], &record.values70[7],
            &record.values70[8], &record.values70[9], &record.values70[10],
            &record.values70[21], &record.values70[22],
            &record.values70[23], &record.values70[24],
            &record.value6A4,
        }};
        for (std::int32_t* const target : targets) {
            if ((flags & (bit | 1u)) != 0) {
                *target = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
                ++field;
            }
            bit <<= 1;
        }
        if ((flags & 0x200001u) != 0) {
            record.value02 = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field));
            ++field;
        }
        if ((flags & 0x400001u) != 0) {
            char name[256];
            network::ExtractDelimitedField_52CED0(payload, '|', field, 255, name);
            input::UnescapeLegacyTextAndNotify_52D2F0(name);
            if (std::strlen(name) <= 16) {
                record.name6AC = cg::text::FromGbkWide(name);
            }
            ++field;
        }
        if ((flags & 0x800001u) != 0) {
            char name[256];
            network::ExtractDelimitedField_52CED0(payload, '|', field, 255, name);
            input::UnescapeLegacyTextAndNotify_52D2F0(name);
            if (std::strlen(name) <= 16) {
                record.name6BD = cg::text::FromGbkWide(name);
            }
            ++field;
        }
        if ((flags & 0x1000001u) != 0) {
            const auto state = static_cast<std::uint16_t>(
                network::ParseDelimitedInteger_52CFA0(payload, '|', field));
            if ((state & 0x10u) != 0) {
                record.flags6AA = static_cast<std::uint16_t>(state & ~0x10u);
                record.follow6D4 = 1;
            } else {
                record.flags6AA = state;
                record.follow6D4 = 0;
            }
            ++field;
        }
        if ((flags & 0x2000001u) != 0) {
            record.values70[25] =
                network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        }
    }
    detail::RefreshPetCount_519920(connection.Owner());
    detail::BuildPetDisplayEntries_518580(connection.Owner().WorldScene().petRecords->data(), connection.Owner().WorldScene().petPairs.data(), 5);
    detail::MarkPetDetailDraftChanged_492250(connection.Owner());
    record.updated510C = 1;
}

// 原函数：0x0050AC20。
void HandlePetSecondaryStatsReply_50AC20(cg::network::CgConnection& connection, const std::int32_t index, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0 || index < 0 || index >= 5) {
        return;
    }
    const auto flags = static_cast<std::uint32_t>(
        network::ParseDelimitedBase62_52D0D0(payload, '|', 1));
    PetRuntimeRecord& record = (*connection.Owner().WorldScene().petRecords)[index];
    if (flags == 0) {
        record.used = 0;
        record.name6AC.clear();
        record.name6BD.clear();
    } else {
        record.used = 1;
        const std::array<std::int32_t*, 19> targets {{
            &record.values70[0], &record.values70[1], &record.values70[2],
            &record.values70[3], &record.values70[4],
            &record.values70[17], &record.values70[18],
            &record.values70[19], &record.values70[20],
            &record.values70[11], &record.values70[12], &record.values70[13],
            &record.values70[14], &record.values70[15], &record.values70[16],
            &record.value6D0,
            &record.values6D8[1], &record.values6D8[2], &record.values6D8[0],
        }};
        std::uint32_t bit = 2;
        std::int32_t field = 2;
        for (std::int32_t* const target : targets) {
            if ((flags & (bit | 1u)) != 0) {
                *target = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
                ++field;
            }
            bit <<= 1;
        }
    }
    detail::RefreshPetCount_519920(connection.Owner());
    detail::BuildPetDisplayEntries_518580(connection.Owner().WorldScene().petRecords->data(), connection.Owner().WorldScene().petPairs.data(), 5);
    detail::MarkPetDetailDraftChanged_492250(connection.Owner());
}

// 原函数：0x0050B0D0。
void HandlePetTechniquesReply_50B0D0(cg::network::CgConnection& connection, const std::int32_t index, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0 || index < 0 || index >= 5) {
        return;
    }
    PetRuntimeRecord& record = (*connection.Owner().WorldScene().petRecords)[index];
    if (record.used == 0) {
        return;
    }
    record.techniquesD8.fill({});
    char name[256];
    char description[256];
    for (std::int32_t field = 2; ; field += 8) {
        const std::int32_t techniqueIndex =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field - 1);
        if (techniqueIndex < 0) {
            break;
        }
        const std::int32_t techniqueId =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        network::ExtractDelimitedField_52CED0(payload, '|', field + 1, 255, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        network::ExtractDelimitedField_52CED0(payload, '|', field + 2, 255, description);
        input::UnescapeLegacyTextAndNotify_52D2F0(description);
        const std::int32_t fp =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 3);
        const std::int32_t techniqueField =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 4);
        const std::int32_t target =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 5);
        const std::int32_t sequence =
            network::ParseDelimitedInteger_52CFA0(payload, '|', field + 6);
        if (techniqueIndex >= kPetTechniqueSlotCount) {
            continue;
        }
        detail::PetTechniqueRecord& technique = record.techniquesD8[techniqueIndex];
        if (std::strlen(name) == 0) {
            technique.name.clear();
            technique.description.clear();
            technique.fp = 0;
            technique.used = 0;
            continue;
        }
        technique.used = 1;
        technique.techniqueId = techniqueId;
        technique.name = cg::text::FromGbkWide(std::strlen(name) <= 24 ? name : "???");
        technique.description = cg::text::FromGbkWide(std::strlen(description) <= 96 ? description : "???");
        technique.fp = fp;
        technique.field = static_cast<std::uint16_t>(techniqueField);
        technique.target = static_cast<std::uint16_t>(target);
        technique.sequence = sequence;
    }
    BuildPetTechniqueDisplayEntries_5185C0(record.techniquesD8.data(), record.techniquePairs650.data(), kPetTechniqueSlotCount);
}

// 原函数：0x005185C0。
void BuildPetTechniqueDisplayEntries_5185C0(
    const detail::PetTechniqueRecord* const source, SkillPairRecord* const destination,
    const std::int32_t count)
{
    for (std::int32_t index = 0; index < count; ++index) {
        destination[index].used = source[index].used;
        destination[index].index = static_cast<std::uint16_t>(index);
        destination[index].sequence = source[index].sequence;
    }
}

// 原函数：0x0043C4B0。
std::int32_t FindBattlePetIndex_43C4B0(session::ClientSession& session)
{
    for (std::int32_t index = 0; index < 5; ++index) {
        const PetRuntimeRecord& pet = (*session.WorldScene().petRecords)[index];
        if (pet.used == 1 && pet.flags6AA == 2) {
            return index;
        }
    }
    return -1;
}

// 原函数：0x0050A300。
void HandlePlayerTitlesReply_50A300(cg::network::CgConnection& connection, const char* const payload)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    char text[256];
    std::int32_t field = 2;
    for (TitleRecord& record : connection.Owner().WorldScene().playerTitles) {
        network::ExtractDelimitedField_52CED0(payload, '|', field - 1, 255, text);
        input::UnescapeLegacyTextAndNotify_52D2F0(text);
        const std::int32_t id = network::ParseDelimitedInteger_52CFA0(payload, '|', field);
        if (id >= 0) {
            record.id = id;
            record.text = cg::text::FromGbkWide(text);
            record.value = network::ParseDelimitedInteger_52CFA0(payload, '|', field + 1);
        } else {
            record.id = -1;
            record.text.clear();
            record.value = -1;
        }
        field += 3;
    }
    detail::CopyTitleRecords_5198A0(
        connection.Owner().WorldScene().sortedPlayerTitles.data(), connection.Owner().WorldScene().playerTitles.data(), 64);
    detail::SortTitleRecords_5198D0(connection.Owner().WorldScene().sortedPlayerTitles.data(), 64);
}

// 原函数：0x00519840。
std::int32_t FindTitleIndexById(session::ClientSession& session, const std::int32_t id)
{
    if (id < 0) {
        return -1;
    }
    for (std::int32_t index = 0; index < 64; ++index) {
        if (session.WorldScene().playerTitles[index].id == id) {
            return index;
        }
    }
    return -1;
}

// R03：唯一阵位表按尺寸增量更新，重复初始化不累加中心偏移。
void CenterBattleLayoutToWindow(session::ClientSession& session)
{
    if (platform::gWindowHeight > 480) {
        const std::size_t extent = static_cast<std::size_t>(platform::gWindowHeight) + 1;
        auto& lines = session.WorldScene().slideTransition.lines;
        if (extent > lines.speed.size()) {
            lines.speed.resize(extent);
            lines.x.resize(extent);
            lines.y.resize(extent);
        }
    }
    auto& appliedOffsetX = session.WorldScene().battle.layoutOffsetX;
    auto& appliedOffsetY = session.WorldScene().battle.layoutOffsetY;
    const std::int32_t offsetX = platform::gWindowWidth > 0 ? (platform::gWindowWidth - 640) / 2 : 0;
    const std::int32_t offsetY = platform::gWindowHeight > 0 ? (platform::gWindowHeight - 480) / 2 : 0;
    const std::int32_t deltaX = offsetX - appliedOffsetX;
    const std::int32_t deltaY = offsetY - appliedOffsetY;
    if (deltaX == 0 && deltaY == 0) {
        return;
    }
    for (auto& point : session.WorldScene().battle.graphicPoints) {
        point[0] += deltaX;
        point[1] += deltaY;
        point[2] += deltaX;
        point[3] += deltaY;
    }
    appliedOffsetX = offsetX;
    appliedOffsetY = offsetY;
}

// 原[0x468520,0x46856A)；零mapId忽略第三参，路径布局保持，返回内部宽文本。
std::wstring FormatMapDataPath_468520(
    const std::int32_t mapId,
    const std::int32_t value9E0434,
    const std::int32_t floor)
{
    if (mapId == 0) {
        return std::format(L"{}\\{}\\{}.dat", kMapPathPrefix, 0, floor);
    }
    return std::format(L"{}\\{}\\{}\\{}.dat", kMapPathPrefix, mapId, value9E0434, floor);
}

// 原函数：0x0046C760。
std::int32_t DrawCurrentAutoMap_46C760(session::ClientSession& session, const std::int32_t x, const std::int32_t y,
    const bool submitPixels)
{
    if (session.WorldScene().map.resourceMode == 1) {
        session.WorldScene().map.autoMapWindowDirty = 1;
        const std::int32_t playerY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t playerX = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(detail::LoadAutoMapWindow_46C840(session, session.WorldScene().map.floor, playerX, playerY));
        const std::int32_t index = session.WorldScene().map.data.autoMapWindowIndex;
        session.WorldScene().map.autoMapWindowDirty = 0;
        const std::int32_t height = gAutoMapWindowSizes55DA94[index].height;
        const std::int32_t width = gAutoMapWindowSizes55DA94[index].width;
        return submitPixels
            ? render::DrawColorAutoMap_44FEB0(x, y, session.WorldScene().map.data.autoMapColors, width, height) : 0;
    }
    if (session.WorldScene().map.autoMapWindowDirty != 0) {
        const std::int32_t playerY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t playerX = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(detail::LoadAutoMapWindow_46C840(session, session.WorldScene().map.floor, playerX, playerY));
        session.WorldScene().map.autoMapWindowDirty = 0;
    }
    const std::int32_t index = session.WorldScene().map.data.autoMapWindowIndex;
    const std::int32_t height = gAutoMapWindowSizes55DA94[index].height;
    const std::int32_t width = gAutoMapWindowSizes55DA94[index].width;
    return submitPixels
        ? render::DrawIndexedAutoMap_44F5C0(x, y, session.WorldScene().map.data.autoMapIndices, width, height) : 0;
}

// 原 [0x4681B0,0x4681F6)：先读 Y/X 快照并恢复窗口，随后顺序清六槽。
std::int32_t __cdecl RestorePlayerMovementSnapshot_4681B0(session::ClientSession& session)
{
    const std::int32_t y =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotY);
    const std::int32_t x =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotX);
    static_cast<void>(detail::SetPlayerMapPosition_468330(session, x, y));
    static_cast<void>(detail::UpdatePlayerMapWindow_468200(session));
    session.WorldScene().movement.pathCount = 0;
    session.WorldScene().movement.pendingDirectionCount = 0;
    session.WorldScene().movement.pathRebuildPending = 0;
    session.WorldScene().movement.leftHoldDurationMs = 0;
    session.WorldScene().movement.leftPressTick = 0;
    return 0;
}

// 原 [0x469810,0x469864)：边界外返回 1，边界内比较第四平面的完整 WORD。
std::int32_t __cdecl IsMapCellBlocked_469810(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    const std::int32_t localX = x - session.WorldScene().map.xStart;
    const std::int32_t localY = y - session.WorldScene().map.yStart;
    if (localX < 0) {
        return 1;
    }
    const std::int32_t width = session.WorldScene().map.spanX;
    if (localX >= width || localY < 0) {
        return 1;
    }
    const std::int32_t height = session.WorldScene().map.spanY;
    if (localY >= height) {
        return 1;
    }
    const std::int32_t index = localX + width * localY;
    return session.WorldScene().map.data.walkability[static_cast<std::size_t>(index)] == 1;
}

// 原函数：0x005093C0。
void HandlePlayerPositionReply_5093C0(cg::network::CgConnection& connection, const std::int32_t x, const std::int32_t y,
    const std::int32_t direction)
{
    static_cast<void>(detail::UpdatePlayerMapWindow_468200(connection.Owner()));
    static_cast<void>(SetPlayerMapCoordinates_519EC0(connection.Owner(), x, y));
    SynchronizePlayerMapActionPosition_519EE0(connection.Owner());
    static_cast<void>(detail::SetPlayerFacingDirection_51A040(connection.Owner(), direction));
}

// 原函数：0x0050D080。
void Sub_50D080(cg::network::CgConnection& connection, const std::int32_t first, const std::int32_t second)
{
    connection.Owner().WorldScene().map.crypt->value9FB918 = static_cast<std::int32_t>(first);

    connection.Owner().WorldScene().map.crypt->valueAF0FE8 = static_cast<std::int32_t>(second);

    const std::uint32_t encoded = connection.Owner().WorldScene().map.crypt->value9FB918.encoded;
    const std::uint32_t mask = connection.Owner().WorldScene().map.crypt->value9FB918.mask;
    const std::uint8_t readCount = connection.Owner().WorldScene().map.crypt->value9FB918.readCount;
    connection.Owner().WorldScene().map.crypt->valueC821E8.encoded = encoded;
    connection.Owner().WorldScene().map.crypt->valueC821E8.mask = mask;
    connection.Owner().WorldScene().map.crypt->valueC821E8.readCount = readCount;
}

// 原函数：0x0050D120。
void HandleBattleEntryReply_50D120(cg::network::CgConnection& networkConnection, const std::int32_t type, const std::int32_t imageNo)
{
    auto& session = networkConnection.Owner();
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (networkConnection.Owner().WorldScene().logoutToTownPending != 0) {
        static_cast<void>(detail::DestroyPlayerMapPresence_519D50(networkConnection.Owner()));
        detail::ClearWorldObjectsAndActions_4464D0(networkConnection.Owner());
        static_cast<void>(RestorePlayerMovementSnapshot_4681B0(networkConnection.Owner()));
        detail::DetachPartyMapActions_51B0F0(networkConnection.Owner());
        session.WorldScene().mapNotice.startTick = 0;
        detail::SynchronizeTimedMapNoticeWindow_455FC0(session);
        detail::ResetTimedMapNotice_455C60(session);

        const std::uint32_t mask = networkConnection.Owner().WorldScene().map.crypt->value9FB918.mask;
        const std::uint32_t encoded = networkConnection.Owner().WorldScene().map.crypt->value9FB918.encoded;
        const std::uint8_t readCount = networkConnection.Owner().WorldScene().map.crypt->value9FB918.readCount;
        networkConnection.Owner().WorldScene().map.crypt->valueC821E8.mask = mask;
        networkConnection.Owner().WorldScene().map.crypt->valueC821E8.encoded = encoded;
        networkConnection.Owner().WorldScene().map.crypt->valueC821E8.readCount = readCount;

        networkConnection.Owner().WorldScene().map.crypt->coordinateSyncPending = std::int32_t{0};

        networkConnection.Owner().WorldScene().map.crypt->rippleGate = std::int32_t{1};

        networkConnection.Owner().WorldScene().movement.directionalTransitionPending = 0;
        static_cast<void>(SetCurrentSceneTypeAndState(networkConnection.Owner(), 9, 1));
        cg::yobi::YobiClearUp_404D30(networkConnection.Owner());
        detail::DetachWorldObjectActions_446610(networkConnection.Owner());

        networkConnection.Owner().WorldScene().map.crypt->rippleGate = std::int32_t{0};
        static_cast<void>(networkConnection.AcknowledgeBattleExit(0));
        return;
    }
    if (type > 0) {
        const bool modeTwo = type == 2;
        networkConnection.Owner().WorldScene().battle.entryPending = 1;
        networkConnection.Owner().WorldScene().battle.battleType = type;
        if (modeTwo) {
            networkConnection.Owner().WorldScene().battle.modeFlag = 1;
        } else {
            networkConnection.Owner().WorldScene().battle.modeFlag = 0;
        }
        networkConnection.Owner().WorldScene().battle.eventDispatchBusy = 0;
        networkConnection.Owner().WorldScene().battle.backgroundImage = imageNo;
        networkConnection.Owner().WorldScene().battle.turnMessagesExhausted = 0;
        auto& battleScene = networkConnection.Owner().WorldScene().battle;
        battleScene.cWriteIndex = 0;
        battleScene.cReadIndex = 0;
        battleScene.mWriteIndex = 0;
        battleScene.mReadIndex = 0;
        battleScene.cText[0] = '\0';
        battleScene.mText[0] = '\0';
        for (std::size_t offset = 0; offset < 0x4000; offset += 0x1000) {
            battleScene.cQueue[offset] = '\0';
            battleScene.mQueue[offset] = '\0';
        }
        battleScene.firstTurnPending = 1;
        return;
    }
    networkConnection.Owner().WorldScene().map.crypt->coordinateSyncPending = std::int32_t{0};
}

// 原函数：0x0050D3C0。
void HandleBattleStreamReply_50D3C0(cg::network::CgConnection& connection, const char* const text)
{
    const char kind = text[0];
    if (kind == 'C') {
        auto& battleScene = connection.Owner().WorldScene().battle;
        const std::int32_t index = battleScene.cWriteIndex;
        char* const destination = battleScene.cQueue.data()
            + static_cast<std::ptrdiff_t>(index) * 0x1000;
        const std::size_t byteCount = std::strlen(text) + 1;
        std::memcpy(destination, text, byteCount);
        const std::int32_t next = index + 1;
        const bool wrap = next >= 4;
        battleScene.cWriteIndex = next;
        if (wrap) {
            battleScene.cWriteIndex = 0;
        }
        return;
    }
    if (kind == 'P') {
        auto& battle = connection.Owner().WorldScene().battle;
        constexpr std::uint32_t ridingFlag = 0x10000u;
        const bool wasRiding = (battle.playerFlags & ridingFlag) != 0;
        const auto previousRidePet = battle.ridePet;
        static_cast<void>(std::sscanf(text + 2, "%X|%X|%X|%X|%X|%X",
            &battle.position, &battle.playerFlags, &battle.skillFlags, &battle.petSkillFlags,
            &battle.rebirthLevel, &battle.ridePet));
        const bool isRiding = (battle.playerFlags & ridingFlag) != 0;
        if (wasRiding != isRiding || (isRiding && previousRidePet != battle.ridePet)) {
            cg::script::ResetAutoBattleActionRecord(connection.Owner());
        }
        return;
    }
    if (kind == 'A') {
        auto& battleScene = connection.Owner().WorldScene().battle;
        static_cast<void>(std::sscanf(text + 2, "%X|%X",
            &battleScene.endBits, &battleScene.turn));
        if (battleScene.firstTurnPending == 1) {
            const std::uint32_t turn = battleScene.turn;
            battleScene.firstTurnPending = 0;
            battleScene.turnSnapshot = turn;
        }
        cg::yobi::EnableCompletedBattleActorIdleAnimation_43BFF0(connection.Owner());
        return;
    }
    if (text[1] == 'U') {
        connection.Owner().WorldScene().battle.exitNotificationPending = 1;
        return;
    }
    if (kind == 'M') {
        auto& battleScene = connection.Owner().WorldScene().battle;
        const std::int32_t index = battleScene.mWriteIndex;
        char* const destination = battleScene.mQueue.data()
            + static_cast<std::ptrdiff_t>(index) * 0x1000;
        const std::size_t byteCount = std::strlen(text) + 1;
        std::memcpy(destination, text, byteCount);
        const std::int32_t next = index + 1;
        const bool wrap = next >= 4;
        battleScene.mWriteIndex = next;
        if (wrap) {
            battleScene.mWriteIndex = 0;
        }
    }
}

// 原函数：0x0050D500。
void HandleBattleResultsReply_50D500(cg::network::CgConnection& connection, const char* const payload)
{
    auto& session = connection.Owner();
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    session.WorldScene().battleResult.pendingMode = 1;
    char row[2048];
    char entry[2048];
    char name[2048];
    std::int32_t field = 1;
    for (BattleResultRecord& record : session.WorldScene().battleResult.records) {
        network::ExtractDelimitedField_52CED0(payload, ',', field, 2047, row);
        ++field;
        record.value00 = static_cast<std::uint16_t>(
            network::ParseDelimitedInteger_52CFA0(row, '|', 1));
        record.value02 = static_cast<std::uint16_t>(
            network::ParseDelimitedInteger_52CFA0(row, '|', 2));
        record.value04 = network::ParseDelimitedBase62_52D0D0(row, '|', 3);
    }

    network::ExtractDelimitedField_52CED0(payload, ',', field, 2047, row);
    ++field;
    for (std::int32_t index = 0; index < 3; ++index) {
        network::ExtractDelimitedField_52CED0(row, '|', index + 1, 2047, entry);
        input::UnescapeLegacyText_52D150(entry);
        session.WorldScene().battleResult.graphics[index] =
            network::ParseDelimitedInteger_52CFA0(entry, '|', 1);
        network::ExtractDelimitedField_52CED0(entry, '|', 2, 2047, name);
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        if (std::strlen(name) <= 28) {
            session.WorldScene().battleResult.names[index] = cg::text::FromGbkWide(name);
        } else {
            session.WorldScene().battleResult.names[index].clear();
        }
    }

    for (BattleSkillResultRecord& record : session.WorldScene().battleResult.skills) {
        network::ExtractDelimitedField_52CED0(payload, ',', field, 2047, row);
        ++field;
        const auto bits = static_cast<std::uint16_t>(
            network::ParseDelimitedInteger_52CFA0(row, '|', 1));
        const std::int16_t parsedValue = std::bit_cast<std::int16_t>(bits);
        record.value00 = parsedValue;
        if (parsedValue < 0) {
            record.value00 = 0;
        }
        const std::int32_t parsedBase62 = network::ParseDelimitedBase62_52D0D0(row, '|', 2);
        record.value04 = parsedBase62;
        if (parsedBase62 < 0) {
            record.value04 = 0;
        }
    }
}

// 原 [0x50CF90,0x50CFF7)：回复序号按 S16 比较，成功时清地图请求状态。
void __cdecl HandleMapTransitionReply_50CF90(cg::network::CgConnection& connection, const std::int32_t sequence,
    const std::int32_t status)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (std::bit_cast<std::int16_t>(connection.Owner().WorldScene().pendingMapTransitionSequence) == sequence) {
        connection.Owner().WorldScene().movement.transitionRequestPending = 0;
        if (status == 0) {
            detail::InvalidateMapDrawPosition_4691D0(connection.Owner());
            connection.Owner().WorldScene().mapRectangleRequestPending = 0;
            connection.Owner().WorldScene().mapTransitionReplyPending = 0;
        } else if (connection.Owner().WorldScene().mapTransitionAwaitingRectangle == 0) {
            connection.Owner().WorldScene().mapTransitionReplyPending = 0;
        }
    } else if (std::bit_cast<std::int16_t>(connection.Owner().WorldScene().pendingDirectionalTransitionSequence) == sequence &&
               status == 0) {
        connection.Owner().WorldScene().movement.directionalTransitionPending = 0;
    }
}

// 原 [0x509090,0x5090FC)：校验成功才清地图请求及一次性状态位。
void __cdecl HandleMapRectangleCrcReply_509090(cg::network::CgConnection& connection, const std::int32_t first,
    const std::int32_t floor, const std::int32_t xStart,
    const std::int32_t yStart, const std::int32_t xEnd,
    const std::int32_t yEnd, const std::int32_t expectedTile,
    const std::int32_t expectedObj, const std::int32_t expectedHit)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0 ||
        detail::CheckMapRectangleCrcAndRequest_469290(
            connection, first, floor, xStart, yStart, xEnd, yEnd,
            expectedTile, expectedObj, expectedHit) == 0) {
        return;
    }
    if (connection.Owner().WorldScene().map.floor == floor) {
        connection.Owner().WorldScene().mapRectangleRequestPending = 0;
    }
    if ((connection.Owner().WorldScene().worldEntryRepliesPendingMask & 1u) != 0) {
        detail::InvalidateMapDrawPosition_4691D0(connection.Owner());
        connection.Owner().WorldScene().worldEntryRepliesPendingMask &= 0xFEu;
    }
}

// 原 [0x509100,0x5093B6)：同一局部帧中的 WORD 写入可覆盖后续原文。
std::int32_t __cdecl HandleMapRectangleDataReply_509100(cg::network::CgConnection& connection, const std::int32_t mapId,
    const std::int32_t floor, const std::int32_t xStart,
    const std::int32_t yStart, const std::int32_t xEnd,
    const std::int32_t yEnd, const char* const payload)
{
    // 原入口只采一次 W32 门禁，非零时透传该样本。
    const std::uint32_t gate = connection.Owner().WorldScene().gameplayRepliesSuppressed;
    if (gate != 0) {
        return std::bit_cast<std::int32_t>(gate);
    }

    constexpr std::size_t frameBytes = 0x10594;
    constexpr std::size_t tileOffset = 0x64;
    constexpr std::size_t tileTextOffset = 0x1064;
    constexpr std::size_t objOffset = 0x5774;
    constexpr std::size_t objTextOffset = 0x6774;
    constexpr std::size_t hitOffset = 0xAE84;
    constexpr std::size_t hitTextOffset = 0xBE84;
    static_assert(std::endian::native == std::endian::little);
    // 原连续帧七段共用存储；仅保留既有整帧零初始化适配。
    std::array<std::uint16_t, frameBytes / 2> frame {};
    char* const bytes = reinterpret_cast<char*>(frame.data());
    std::uint16_t* const tile = frame.data() + tileOffset / 2;
    std::uint16_t* const obj = frame.data() + objOffset / 2;
    std::uint16_t* const hit = frame.data() + hitOffset / 2;
    char* const tileText = bytes + tileTextOffset;
    char* const objText = bytes + objTextOffset;
    char* const hitText = bytes + hitTextOffset;
    char* const field = bytes;

    static_cast<void>(network::ExtractDelimitedField_52CED0(
        payload, '|', 1, 0x470F, tileText));
    static_cast<void>(network::ExtractDelimitedField_52CED0(
        payload, '|', 2, 0x470F, objText));
    static_cast<void>(network::ExtractDelimitedField_52CED0(
        payload, '|', 3, 0x470F, hitText));

    const std::int32_t firstStatus = network::ExtractDelimitedField_52CED0(
        tileText, ',', 1, 99, field);
    tile[0] = static_cast<std::uint16_t>(network::Base62Decode_52D050(field));
    static_cast<void>(network::ExtractDelimitedField_52CED0(
        objText, ',', 1, 99, field));
    obj[0] = static_cast<std::uint16_t>(network::Base62Decode_52D050(field));
    static_cast<void>(network::ExtractDelimitedField_52CED0(
        hitText, ',', 1, 99, field));
    hit[0] = static_cast<std::uint16_t>(network::Base62Decode_52D050(field));

    if (firstStatus != 1) {
        std::size_t item = 1;
        std::int32_t ordinal = 2;
        std::int32_t status;
        do {
            status = network::ExtractDelimitedField_52CED0(
                tileText, ',', ordinal, 99, field);
            tile[item] = static_cast<std::uint16_t>(
                network::Base62Decode_52D050(field));
            static_cast<void>(network::ExtractDelimitedField_52CED0(
                objText, ',', ordinal, 99, field));
            obj[item] = static_cast<std::uint16_t>(
                network::Base62Decode_52D050(field));
            static_cast<void>(network::ExtractDelimitedField_52CED0(
                hitText, ',', ordinal, 99, field));
            hit[item] = static_cast<std::uint16_t>(
                network::Base62Decode_52D050(field));
            ++item;
            ++ordinal;
        } while (status != 1);
    }

    static_cast<void>(detail::WriteMapCacheRectangle_4688A0(connection.Owner(),
        mapId, floor, xStart, yStart, xEnd, yEnd, tile, obj, hit));
    if ((connection.Owner().WorldScene().map.waitingForRectangleData != 0 || connection.Owner().WorldScene().mapRectangleRequestPending != 0)
        && connection.Owner().WorldScene().map.floor == floor) {
        detail::InvalidateMapDrawPosition_4691D0(connection.Owner());
        connection.Owner().WorldScene().mapRectangleRequestPending = 0;
    }
    // 原先取 BYTE 标记和当前地图号，再发布清位后的同一样本。
    const std::uint8_t replyFlags = connection.Owner().WorldScene().worldEntryRepliesPendingMask;
    const std::int32_t currentMapId = std::bit_cast<std::int32_t>(connection.Owner().WorldScene().map.mapId);
    connection.Owner().WorldScene().worldEntryRepliesPendingMask = static_cast<std::uint8_t>(replyFlags & 0xFEu);

    if (currentMapId == mapId
        && connection.Owner().WorldScene().map.floor == floor
        && (connection.Owner().WorldScene().map.crypt->playerX - 10) <= xStart
        && xEnd <= (connection.Owner().WorldScene().map.crypt->playerX + 10)
        && (connection.Owner().WorldScene().map.crypt->playerY - 10) <= yStart
        && yEnd <= (connection.Owner().WorldScene().map.crypt->playerY + 10)) {
        connection.Owner().WorldScene().movement.mapWindowReloadPending = 1;
    }

    const std::uint32_t state = connection.Owner().WorldScene().mapTransitionAwaitingRectangle;
    if (state != 1) {
        return std::bit_cast<std::int32_t>(state);
    }
    const std::int32_t currentFloor = connection.Owner().WorldScene().map.floor;
    if (currentFloor != floor) {
        return currentFloor;
    }
    connection.Owner().WorldScene().mapTransitionReplyPending = 0;
    connection.Owner().WorldScene().mapTransitionAwaitingRectangle = 0;
    connection.Owner().WorldScene().mapNameReceivedDuringTransition = 0;
    return 0;
}

// 原 [0x5093F0,0x509548)：保留地图保存、场景清理和加密对象赋值顺序。
std::int32_t __cdecl HandleMapChangeReply_5093F0(cg::network::CgConnection& connection, const std::int32_t a2, const std::int32_t a3,
    const std::int32_t a4, const std::int32_t a5, const std::int32_t a6,
    const std::int32_t a7, const std::int32_t a8, const std::int32_t a9,
    const std::int32_t a10, const std::int32_t a11, const std::int32_t a12,
    const std::int32_t a13)
{
    const std::uint8_t priorFlag = connection.Owner().WorldScene().worldEntryRepliesPendingMask;
    connection.Owner().WorldScene().mapRectangleRequestPending = 1;
    if (priorFlag == 0 && connection.Owner().WorldScene().sceneType == 9) {
        if (connection.Owner().WorldScene().mapTransitionObservationPrepared == 0) {
            connection.Owner().WorldScene().sceneState = 200;
            static_cast<void>(detail::PrepareMapTransitionObservationState_51D5B0(connection.Owner()));
        }
        static_cast<void>(detail::DestroyPlayerMapPresence_519D50(connection.Owner()));
        connection.Owner().WorldScene().mapTransitionObservationPrepared = 0;
    }

    static_cast<void>(detail::EnsureMapCacheFile_468570(
        connection.Owner().WorldScene().map.cachePathKey, a2, a3, a4, a5, a8, a9));
    detail::SetWorldMapMetadata_4682E0(connection.Owner(),
        static_cast<std::uint32_t>(a2), a3,
        static_cast<std::uint32_t>(a4), static_cast<std::uint32_t>(a5),
        static_cast<std::uint32_t>(a8), static_cast<std::uint32_t>(a9),
        static_cast<std::uint32_t>(a10), a12);
    static_cast<void>(detail::SetPlayerMapPosition_468330(connection.Owner(), a6, a7));
    detail::ClearWorldObjectsAndActions_4464D0(connection.Owner());

    const std::uint32_t mask = connection.Owner().WorldScene().map.crypt->value9FB918.mask;
    const std::uint32_t encoded = connection.Owner().WorldScene().map.crypt->value9FB918.encoded;
    const std::uint8_t readCount = connection.Owner().WorldScene().map.crypt->value9FB918.readCount;
    connection.Owner().WorldScene().map.crypt->valueC821E8.mask = mask;
    connection.Owner().WorldScene().map.waitingForRectangleData = 0;
    connection.Owner().WorldScene().map.crypt->valueC821E8.encoded = encoded;
    connection.Owner().WorldScene().map.crypt->valueC821E8.readCount = readCount;

    connection.Owner().WorldScene().map.crypt->value9E03C0 = std::int32_t{0};
    static_cast<void>(RestorePlayerMovementSnapshot_4681B0(connection.Owner()));

    if (a11 > 0) {
        connection.Owner().WorldScene().pendingMapBgmIndex = static_cast<std::uint32_t>(a11);
        connection.Owner().WorldScene().mapBgmChangePending = 1;
    }
    connection.Owner().WorldScene().movementPathFourth = static_cast<std::uint32_t>(a13);
    return a11 > 0 ? a13 : a11;
}

// 原 [0x509550,0x509642)：原位反转义、两段提取与地图回复状态发布。
// 原地图名分段字节复制按用户要求改为GBK转宽字符串赋值；提取、长度判断、调色板和返回保持。
std::int32_t __cdecl HandleMapNameReply_509550(cg::network::CgConnection& connection, char* const payload)
{
    std::array<char, 256> text;
    std::array<char, 32> number;
    input::UnescapeLegacyText_52D150(payload);
    static_cast<void>(network::ExtractDelimitedField_52CED0(
        payload, '|', 1, 255, text.data()));
    input::UnescapeLegacyTextAndNotify_52D2F0(text.data());

    const char* const selected =
        std::strlen(text.data()) > 24 ? kUnknownText554590 : text.data();
    connection.Owner().WorldScene().map.name = cg::text::FromGbkWide(selected);
    connection.Owner().WorldScene().pendingMapPaletteIndex = -2;

    static_cast<void>(network::ExtractDelimitedField_52CED0(
        payload, '|', 2, 31, number.data()));
    if (number[0] == '\0') {
        connection.Owner().WorldScene().pendingMapPaletteIndex = -1;
    } else {
        const std::int32_t value = std::atoi(number.data());
        connection.Owner().WorldScene().pendingMapPaletteIndex = value;
        if (value < 0) {
            connection.Owner().WorldScene().pendingMapPaletteIndex = -1;
        }
    }
    if (connection.Owner().WorldScene().mapTransitionReplyPending == 1) {
        connection.Owner().WorldScene().mapNameReceivedDuringTransition = 1;
    }
    return 1;
}

// 原 [51D640,51D6E3)：恢复 C82204 后拷贝整面，queueMode 固定写回 1。
std::uint32_t CaptureMapTilesForTransition_51D640(session::ClientSession& session)
{
    const bool submitPixels = cg::session::GetClientHost().CurrentSession() == &session;
    static_cast<void>(detail::InitializeMapProjectionOrigin_468F70(session));
    cg::render::gGraphicQueue.count = 0;
    cg::render::gTextQueue.count = 0;
    static_cast<void>(render::ResetGraphicCache_456D30());
    static_cast<void>(detail::LoadAndDrawMapTiles_469030(session));
    render::SortTextures_520790();
    if (submitPixels) {
        static_cast<void>(render::ClearSurface_4512C0(session.WorldScene().backgroundColor));
    }
    const std::uint8_t previousC82204 = session.WorldScene().map.surfaceCacheEnabled;
    session.WorldScene().map.surfaceCacheEnabled = 0;
    render::gRenderQueueMode103CF10 = 0;
    render::DrawAllQueued_520DD0(session);
    session.WorldScene().map.surfaceCacheEnabled = previousC82204;
    if (submitPixels) {
        static_cast<void>(render::CopyBackToTemp());
    }
    render::gRenderQueueMode103CF10 = 1;
    cg::render::gGraphicQueue.count = 0;
    cg::render::gTextQueue.count = 0;
    static_cast<void>(render::ResetGraphicCache_456D30());
    const std::uint64_t tick = platform::ReadTickCount64();
    if (submitPixels) {
        platform::gLastRenderDt = static_cast<double>(tick);
    }
    return static_cast<std::uint32_t>(tick);
}

// GTP01：原 [0x50C870,0x50C8C8)；保两次 time/旧 adjustment，持有时段交调色板后再发布两字段。
std::int32_t __cdecl HandlePlayerWorldTimeReply_50C870(cg::network::CgConnection& connection, const std::int32_t playerValue,
    const std::int32_t timeOffset, const std::int32_t pathValue,
    const std::int32_t adjustment)
{
    static_cast<void>(detail::SetPlayerObjectIndex_519EB0(connection.Owner(), playerValue));
    connection.Owner().WorldScene().gameTime.serverSeconds = std::bit_cast<std::uint32_t>(timeOffset);
    connection.Owner().WorldScene().gameTime.localSeconds = static_cast<std::uint64_t>(
        ::_time64(nullptr));
    static_cast<void>(UpdateGameTime(connection.Owner(), &connection.Owner().WorldScene().gameTime.value));
    const std::int32_t category = GetCate_458EC0(&connection.Owner().WorldScene().gameTime.value);
    connection.Owner().WorldScene().map.currentDayPeriod = category;
    static_cast<void>(render::SelectSessionPalette(connection.Owner(), category, 0));
    connection.Owner().WorldScene().map.cachePathKey = pathValue;
    connection.Owner().WorldScene().gameTime.adjustmentSeconds = std::bit_cast<std::uint32_t>(adjustment);
    return adjustment;
}

// 原 [0x46CF00, 0x46CF1A)；上界外返回入口位模式，上界内读唯一共享表。
std::int32_t __cdecl ResolveMapGraphicNumber_46CF00(const std::int32_t value)
{
    if (static_cast<std::uint32_t>(value) >= 65536u) {
        return value;
    }
    if (value < 0) {
        return 0;
    }
    return gMapGraphicNumbersC35010[static_cast<std::size_t>(value)];
}

// WDG01：原 [0x46F8F0,0x46F92B)；上/下界比较后各重新取 F32，再加减、写回并重来。
void __cdecl NormalizeAngleDegrees_46F8F0(float* const value)
{
    constexpr float kFullTurn = 360.0F;
    for (;;) {
        const float upperValue = *value;
        if (upperValue >= 360.0) {
            const float updateValue = *value;
            *value = updateValue - kFullTurn;
            continue;
        }

        const float lowerValue = *value;
        if (lowerValue >= 0.0) {
            return;
        }
        const float updateValue = *value;
        *value = updateValue + kFullTurn;
    }
}

// 原 [0x46F930,0x46F94E)：F32 归一化、向零截断索引，直接返回原表 F64 值。
double __cdecl LookupSineDegrees_46F930(float angle)
{
    NormalizeAngleDegrees_46F8F0(&angle);
    const std::int32_t index = static_cast<std::int32_t>(angle);
    return gAngleTable55DF10[static_cast<std::size_t>(index)];
}

// 原 [0x46F950,0x46F967)：先将 +90 的结果写为 F32，再透传表读取结果。
double __cdecl LookupCosineDegrees_46F950(const float angle)
{
    const float shifted = angle + 90.0F;
    return LookupSineDegrees_46F930(shifted);
}

// 原 [0x46F970,0x46FACF)：原表插值及八路象限修正，F32 写槽独立保留。
double __cdecl GetVectorAngleDegrees_46F970(const float first, const float second)
{
    if (first == 0.0F && second == 0.0F) {
        return 0.0;
    }

    const bool firstNegative = first < 0.0F;
    const bool secondNegative = second < 0.0F;
    const double firstAbs = firstNegative ? -first : first;
    const double secondAbs = secondNegative ? -second : second;
    const bool swapAxes = firstAbs < secondAbs;
    const std::int32_t selector =
        (firstNegative ? 1 : 0) + (secondNegative ? 2 : 0) + (swapAxes ? 4 : 0);
    const double scaled =
        (swapAxes ? firstAbs / secondAbs : secondAbs / firstAbs) * 64.0;
    const std::int32_t index = static_cast<std::int32_t>(scaled);
    const std::int32_t nextIndex = index + 1 > 64 ? 64 : index + 1;
    const float fraction = static_cast<float>(scaled - index);
    const double leftSample = gAngleTable55EA50[static_cast<std::size_t>(index)];
    const double firstWeight = 1.0 - fraction;
    const double left = leftSample * firstWeight;
    const double rightSample = gAngleTable55EA50[static_cast<std::size_t>(nextIndex)];
    const double right = rightSample * fraction;
    const float angle = static_cast<float>(left + right);

    switch (selector) {
    case 0: return angle;
    case 1: return 180.0 - angle;
    case 2: return 360.0 - angle;
    case 3: return angle + 180.0;
    case 4: return 90.0 - angle;
    case 5: return angle + 90.0;
    case 6: return angle + 270.0;
    case 7: return 270.0 - angle;
    default: return 0.0;
    }
}

// 原函数：0x0046FB80。
double GetSquaredWorldDistance_46FB80(
    const float x, const float y, const float targetX, const float targetY)
{
    const double differenceX = static_cast<double>(targetX) - x;
    const double differenceY = static_cast<double>(targetY) - y;
    const double squaredY = differenceY * differenceY;
    const double squaredX = differenceX * differenceX;
    return squaredY + squaredX;
}

// WDG01：原 [0x46CDF0,0x46CE25)；查表加原偏移落 F32、原地归一后重取，乘原常量转 S64。
std::int64_t __cdecl GetEightWayMapDirection_46CDF0(const float first, const float second)
{
    const double direction = GetVectorAngleDegrees_46F970(first, second);
    const float offset = 112.5F;
    float angle = static_cast<float>(direction + offset);
    NormalizeAngleDegrees_46F8F0(&angle);
    constexpr float multiplier = 1.0F / 45.0F;
    return static_cast<std::int64_t>(
        static_cast<double>(angle) * multiplier);
}

// 原[440B50,440B6C)：只采一次场景值，以U32比较250..252。
std::int32_t IsObservationSceneTransitionActive_440B50(session::ClientSession& session)
{
    const auto scene = static_cast<std::uint32_t>(session.WorldScene().sceneState);
    return scene >= 250u && scene <= 252u ? 1 : 0;
}

// 原 [0x4410E0,0x4410E6)：无状态固定返回叶。
std::int32_t GetActorStatusIconCount_4410E0()
{
    return 0x11;
}

std::uint32_t ReadPlayerFlags18A(session::ClientSession& session) noexcept
{
    // 原FDA88A一次跨字段W32读取，flags18A与flags18C低W16相邻。
    const auto* const bytes = reinterpret_cast<const std::uint8_t*>(&(*session.WorldScene().player));
    std::uint32_t flags;
    std::memcpy(&flags, bytes + offsetof(PlayerRuntimeSlots, flags18A), sizeof(flags));
    return flags;
}

// 原函数：0x00405B40。
std::int32_t GetBattlePetPosition_405B40(const std::int32_t position)
{
    if ((position >= 0 && position < 5) || (position >= 10 && position < 15)) {
        return position + 5;
    }
    return position - 5;
}

// BEI01：原九条，所属会话玩家item区8..27逐used W16统计；原正文保持，运行待。
// 原函数：0x00518C60。
std::int32_t CountFreeInventorySlots_518C60(session::ClientSession& session)
{
    std::int32_t count = 0;
    for (std::int32_t slot = 8; slot < 28; ++slot) {
        if (session.WorldScene().playerItems[slot].used == 0) {
            ++count;
        }
    }
    return count;
}

const std::wstring& GetPlayerJobName(session::ClientSession& session) noexcept
{
    return session.WorldScene().playerSkills.jobName;
}

void ConsumeBattlePlayerTimer(session::ClientSession& session, const std::int32_t seconds)
{
    const std::int32_t remaining = session.WorldScene().player->timerRemaining0C - 1000 * seconds;
    const bool negative = remaining < 0;
    session.WorldScene().player->timerRemaining0C = remaining;
    if (negative) {
        session.WorldScene().player->timerRemaining0C = 0;
    }
}

// SHP01：原玩家正加点优先，否则五S16配对首个宠物非零加点位置；返回5/6原哨兵。
// 原函数：0x00504B10。
std::int32_t FindAttributeAllocationHintTarget_504B10(session::ClientSession& session)
{
    if (session.WorldScene().unspentAttributePoints > 0) {
        return 5;
    }
    for (std::int32_t position = 0; position < 5; ++position) {
        const std::int16_t index = std::bit_cast<std::int16_t>(session.WorldScene().petPairs[position].index);
        if ((*session.WorldScene().petRecords)[index].lvFlag6C != 0) {
            return position;
        }
    }
    return 6;
}

// G04：五S16配对顺序，used且伤势大于0才返回原宠物编号，未命中-1。
// 原函数：0x00504B60。
std::int32_t FindFirstInjuredPet_504B60(session::ClientSession& session)
{
    for (std::int32_t position = 0; position < 5; ++position) {
        if (session.WorldScene().petPairs[position].used == 0) {
            continue;
        }
        const std::int16_t index = std::bit_cast<std::int16_t>(session.WorldScene().petPairs[position].index);
        if ((*session.WorldScene().petRecords)[index].values70[25] > 0) {
            return index;
        }
    }
    return -1;
}

std::int16_t ReadPlayerTribe(session::ClientSession& session) noexcept
{
    return std::bit_cast<std::int16_t>(session.WorldScene().player->value00);
}

std::uint8_t ReadPlayerActionFlagsByte(session::ClientSession& session) noexcept
{
    return reinterpret_cast<const unsigned char*>(&session.WorldScene().player->flags18C)[2];
}

std::uint16_t ReadPlayerActionFlags(session::ClientSession& session) noexcept
{
    return static_cast<std::uint16_t>(session.WorldScene().player->flags18C >> 16);
}

void ClearPlayerActionFlags(session::ClientSession& session, const std::uint16_t mask) noexcept
{
    session.WorldScene().player->flags18C &= ~(static_cast<std::uint32_t>(mask) << 16);
}

void SetPlayerActionFlags(session::ClientSession& session, const std::uint16_t mask) noexcept
{
    session.WorldScene().player->flags18C |= static_cast<std::uint32_t>(mask) << 16;
}

void CopyPlayerBarValues(
    session::ClientSession& session,
    platform::LegacyCryptInt* const hp, platform::LegacyCryptInt* const maxHp,
    platform::LegacyCryptInt* const fp, platform::LegacyCryptInt* const maxFp)
{
    *hp = session.WorldScene().player->hp;
    *maxHp = session.WorldScene().player->maxHp;
    *fp = session.WorldScene().player->fp;
    *maxFp = session.WorldScene().player->maxFp;
}

const wchar_t* GetTitleText(session::ClientSession& session, const std::int32_t index) noexcept
{
    // 未装备或无效索引返回空文本；修正原FF0510+index*1Ch越界读。
    if (index < 0 || index >= static_cast<std::int32_t>(session.WorldScene().playerTitles.size())) {
        return L"";
    }
    return session.WorldScene().playerTitles[index].text.data();
}

const wchar_t* GetPlayerDisplayText(session::ClientSession& session, const std::int16_t mode) noexcept
{
    switch (mode) {
    case 1: return session.WorldScene().player->name.data();
    case 2: return session.WorldScene().player->ownTitle.data();
    case 3: return GetTitleText(session, session.WorldScene().player->titleIndex100);
    case 4: return session.WorldScene().player->text12A.data();
    case 5: return session.WorldScene().player->text14B.data();
    case 6: return session.WorldScene().player->text15BB8.data();
    default: return nullptr;
    }
}

std::int16_t ReadDirectionDeltaX(const std::int16_t direction) noexcept
{
    return gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].x;
}

std::int16_t ReadDirectionDeltaY(const std::int16_t direction) noexcept
{
    return gDirectionDeltas55D9DC[static_cast<std::size_t>(direction)].y;
}

cg::yobi::YobiAction* ReadPetMapAction(session::ClientSession& session, const std::int16_t index) noexcept
{
    return session.WorldScene().petMapSlots[static_cast<std::size_t>(index)].action;
}

std::uint32_t ReadPetMapObjectIndex(session::ClientSession& session, const std::int16_t index) noexcept
{
    return session.WorldScene().petMapSlots[static_cast<std::size_t>(index)].objectIndex;
}

std::uint16_t ReadPetMapFlags(session::ClientSession& session, const std::int16_t index) noexcept
{
    return session.WorldScene().petMapSlots[static_cast<std::size_t>(index)].flags;
}

// 六请求的门禁、声音和计时差异见doc/ui_windows/window_4.md。
// 原函数：0x00470050。
void RequestDuelWithFacingPlayer_470050(session::ClientSession& session)
{
    auto& interaction = session.UiFrame().native.interaction;
    const std::int32_t direction = session.WorldScene().player->direction;
    if (direction < 0) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::int32_t deltaX = gDirectionDeltas55D9DC[direction].x;
    const std::int32_t deltaY = gDirectionDeltas55D9DC[direction].y;
    const std::int32_t targetY =
        (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
    const std::int32_t targetX =
        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
    const std::int32_t target = detail::HasWorldObjectAt_4450D0(session, targetX, targetY, 8);
    const std::uint16_t follow = session.WorldScene().partyActive;
    if ((follow != 0 && (follow != 1 || (ReadPlayerFlags18A(session) & 0x100u) == 0))
        || target != 1 || session.WorldScene().movement.transitionRequestPending != 0 || session.WorldScene().movement.directionalTransitionPending != 0
        || !(session.WorldScene().map.crypt->coordinateSyncPending == 0)) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (interaction.actionTick + 500u < now) {
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(session.Connection().SendDuelRequest(x, y));
        interaction.actionTick = platform::ReadTickCount64();
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

// 原函数：0x00470150。
void RequestSpectateFacingBattle_470150(session::ClientSession& session)
{
    auto& interaction = session.UiFrame().native.interaction;
    const std::int32_t direction = session.WorldScene().player->direction;
    if (direction < 0) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::int32_t deltaX = gDirectionDeltas55D9DC[direction].x;
    const std::int32_t deltaY = gDirectionDeltas55D9DC[direction].y;
    std::int32_t target = 0;
    if (detail::IsMapBattleSpectatingAllowed_455A90() == 1) {
        const std::int32_t targetY =
            (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
        const std::int32_t targetX =
            (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
        target = detail::HasWorldObjectAtWithFlags_4451F0(session, targetX, targetY, 8, 0xC400, 0);
    }
    const std::uint16_t follow = session.WorldScene().partyActive;
    if ((follow != 0 && (follow != 1 || (ReadPlayerFlags18A(session) & 0x100u) == 0))
        || target != 1 || session.WorldScene().movement.transitionRequestPending != 0 || session.WorldScene().movement.directionalTransitionPending != 0
        || !(session.WorldScene().map.crypt->coordinateSyncPending == 0)) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (interaction.actionTick + 500u < now) {
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(session.Connection().SendSpectateRequest(x, y));
        interaction.actionTick = platform::ReadTickCount64();
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

// 原函数：0x00470270。
void RequestPartyJoinOrLeave_470270(session::ClientSession& session)
{
    auto& interaction = session.UiFrame().native.interaction;
    const bool joinTeam = session.WorldScene().partyActive == 0;
    if (joinTeam) {
        const std::int32_t direction = session.WorldScene().player->direction;
        if (direction < 0) {
            static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
            return;
        }
        const std::int32_t deltaX = gDirectionDeltas55D9DC[direction].x;
        const std::int32_t deltaY = gDirectionDeltas55D9DC[direction].y;
        const std::int32_t targetY =
            (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
        const std::int32_t targetX =
            (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
        if (detail::HasWorldObjectAtWithoutFlags_4452A0(session, targetX, targetY, 0x28, 0x400, 0) != 1) {
            static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
            return;
        }
    }
    if (session.WorldScene().movement.transitionRequestPending != 0 || session.WorldScene().movement.directionalTransitionPending != 0
        || !(session.WorldScene().map.crypt->coordinateSyncPending == 0)) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (interaction.actionTick + 500u < now) {
        if (joinTeam && (ReadPlayerFlags18A(session) & 0x100u) != 0) {
            return;
        }
        const std::int32_t mode = joinTeam ? 1 : 0;
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(session.Connection().SendTeamJoinLeaveRequest(x, y, mode));
        interaction.actionTick = platform::ReadTickCount64();
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

// 原函数：0x004703C0。
void RequestFacingPlayerContactCard_4703C0(session::ClientSession& session)
{
    auto& interaction = session.UiFrame().native.interaction;
    const std::int32_t direction = session.WorldScene().player->direction;
    if (direction < 0) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::int32_t deltaX = gDirectionDeltas55D9DC[direction].x;
    const std::int32_t deltaY = gDirectionDeltas55D9DC[direction].y;
    const std::int32_t targetY =
        (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
    const std::int32_t targetX =
        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
    if (detail::HasWorldObjectAt_4450D0(session, targetX, targetY, 8) != 1
        || session.WorldScene().movement.transitionRequestPending != 0 || session.WorldScene().movement.directionalTransitionPending != 0
        || !(session.WorldScene().map.crypt->coordinateSyncPending == 0)) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (interaction.actionTick + 500u < now) {
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(session.Connection().SendContactCardRequest(x, y));
        interaction.actionTick = platform::ReadTickCount64();
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

// 原函数：0x004704A0。
void RequestNearbyPlayerTrade_4704A0(session::ClientSession& session)
{
    auto& interaction = session.UiFrame().native.interaction;
    const std::int32_t direction = session.WorldScene().player->direction;
    if (direction < 0) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::int32_t deltaX = gDirectionDeltas55D9DC[direction].x;
    const std::int32_t deltaY = gDirectionDeltas55D9DC[direction].y;
    const std::int32_t firstY =
        (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
    const std::int32_t firstX =
        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
    const std::int32_t first = detail::HasWorldObjectAt_4450D0(session, firstX, firstY, 8);
    const std::int32_t secondY =
        (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY * 2));
    const std::int32_t secondX =
        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX * 2));
    const std::int32_t second = detail::HasWorldObjectAt_4450D0(session, secondX, secondY, 8);
    if (session.WorldScene().partyActive != 1 && first != 1 && second != 1) {
        AppendChatMessage_44B050(session, L"没有可交易的对象！" /* 原常量参考：0x00556CC4。 */, 4, 0);
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    if (session.WorldScene().movement.transitionRequestPending == 0 && session.WorldScene().movement.directionalTransitionPending == 0
        && (session.WorldScene().map.crypt->coordinateSyncPending == 0)) {
        const std::uint64_t now = platform::ReadTickCount64();
        if (interaction.actionTick + 500u < now) {
            static_cast<void>(session.Connection().SendTradeRequest());
            interaction.actionTick = platform::ReadTickCount64();
        }
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

// 原函数：0x00470670。
void RequestFacingPlayerGuildInvitation_470670(session::ClientSession& session)
{
    auto& interaction = session.UiFrame().native.interaction;
    const std::int32_t direction = session.WorldScene().player->direction;
    if (direction < 0) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::int32_t deltaX = gDirectionDeltas55D9DC[direction].x;
    const std::int32_t deltaY = gDirectionDeltas55D9DC[direction].y;
    const std::int32_t targetY =
        (session.WorldScene().map.crypt->playerY + static_cast<std::int32_t>(deltaY));
    const std::int32_t targetX =
        (session.WorldScene().map.crypt->playerX + static_cast<std::int32_t>(deltaX));
    if (detail::HasWorldObjectAt_4450D0(session, targetX, targetY, 8) != 1
        || session.WorldScene().movement.transitionRequestPending != 0 || session.WorldScene().movement.directionalTransitionPending != 0
        || !(session.WorldScene().map.crypt->coordinateSyncPending == 0)) {
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::int32_t rank = cg::world::ReadGuildTextIndex10514B0(session);
    if ((cg::world::ReadGuildRankFlagsByte1051514(session, rank) & 1u) == 0) {
        AppendChatMessage_44B050(session, LR"(您没有家族唷，所以不能邀请对方捏...^^")" /* 原常量参考：0x005862AC。 */, 4, 0);
        static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return;
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (interaction.actionTick + 500u < now) {
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(session.Connection().SendGuildInvitation(x, y));
        interaction.actionTick = platform::ReadTickCount64();
    }
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
}

// 原函数：0x004FA8E0。
void RequestPlayerEmote_4FA8E0(session::ClientSession& session, const std::int32_t index)
{
    static_cast<void>(detail::RequestEmoteWithResult_4FA8E0(session, index));
}

// 原函数：0x00519EC0。
std::uint32_t SetPlayerMapCoordinates_519EC0(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    return detail::SetPlayerMapPosition_468330(session, x, y);
}

// 原函数：0x0051C0D0。
std::int32_t ResolveRidingCharacterImage_51C0D0(const std::int32_t imageNo)
{
    // 保留原区段顺序和两种除法，不扩展为通用图号规则。
    struct ImageRange {
        std::int32_t first;
        std::int32_t last;
        std::int32_t base;
    };
    constexpr ImageRange grouped[] {
        {100000, 100173, 114000}, {100250, 100423, 114028},
        {105000, 105173, 114056}, {105250, 105423, 114084},
        {106000, 106173, 114112}, {106250, 106423, 114140},
        {105500, 105548, 112000},
    };
    for (const auto& range : grouped) {
        if (imageNo >= range.first && imageNo <= range.last) {
            const std::int32_t offset = imageNo - range.first;
            return offset % 25 / 6 + 4 * (offset / 25) + range.base;
        }
    }
    constexpr ImageRange linear[] {
        {104400, 104429, 112010}, {104430, 104459, 112015},
        {104460, 104489, 112020}, {104490, 104519, 112025},
        {120100, 120123, 120148}, {120124, 120147, 120152},
    };
    for (const auto& range : linear) {
        if (imageNo >= range.first && imageNo <= range.last) {
            return (imageNo - range.first) / 6 + range.base;
        }
    }
    if (imageNo >= 120156 && imageNo <= 120159) {
        return imageNo - 8;
    }
    if (imageNo >= 120160 && imageNo <= 120163) {
        return imageNo - 8;
    }
    if (imageNo == 100900) {
        return 114169;
    }
    if (imageNo == 100901) {
        return 114168;
    }
    return imageNo;
}

// 原函数：0x0051BEE0。
void SuspendPlayerForObservation_51BEE0(session::ClientSession& session)
{
    reinterpret_cast<unsigned char*>(&session.WorldScene().player->flags18C)[2] |= 0x80u;
}

// 原函数：0x0051BEC0。
std::int32_t GetPlayerStatusIcon_51BEC0(session::ClientSession& session)
{
    const std::uint8_t flags =
        reinterpret_cast<const std::uint8_t*>(&session.WorldScene().player->flags18C)[2];
    const std::int32_t value = session.WorldScene().player->value190;
    return (flags & 2u) != 0 ? value : 0;
}

// 原函数：0x0051BE50。
std::int8_t RequestPlayerStatusIcon_51BE50(session::ClientSession& session, const std::int32_t requested)
{
    const std::uint8_t flags =
        reinterpret_cast<const std::uint8_t*>(&session.WorldScene().player->flags18C)[2];
    if ((flags & 2u) != 0 && session.WorldScene().player->value190 == requested) {
        return std::bit_cast<std::int8_t>(flags);
    }

    std::int32_t value = requested;
    if (value < 0 || value >= GetActorStatusIconCount_4410E0()) {
        value = 0;
    }
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerSnapshotX);
    const auto result =
        session.Connection().SendPlayerMotionRequest(x, y, value);
    // 原51BE97/51BEA5：先W8置位，动作0时另作同地址W16清位。
    auto* const actionBytes = reinterpret_cast<std::uint8_t*>(&session.WorldScene().player->flags18C) + 2;
    actionBytes[0] |= 2u;
    if (value == 0) {
        std::uint16_t actionFlags;
        std::memcpy(&actionFlags, actionBytes, sizeof(actionFlags));
        actionFlags &= 0xFFFDu;
        std::memcpy(actionBytes, &actionFlags, sizeof(actionFlags));
    }
    session.WorldScene().player->value190 = value;
    return std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(result));
}

// 原 [0x46BD40,0x46BD57)：按指令顺序清四个独立 W32 槽，返回完整 EAX32 零。
std::int32_t ResetMapDrawCacheCounts_46BD40()
{
    detail::gPrimaryMapGraphicCount_9FB934 = 0;
    detail::gMapObjectGraphicCount_9FB928 = 0;
    detail::gSpecialMapGraphicCount_9A86C0 = 0;
    detail::gMapAttachmentDrawCount_9A7F78 = 0;
    return 0;
}

} // namespace cg::world
