#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/ui/HitTest.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "../../world/ChatHistory.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"
#include <algorithm>

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowBankElementId : ElementId {
    FocusAmountInput = 1,
    ButtonCloseIcon = 2,
    ButtonClose = 3,
    ButtonFirstPage = 4,
    ButtonSecondPage = 5,
    DrawFirstPageSelection = 6,
    DrawSecondPageSelection = 7,
    TabItems = 8,
    TabPets = 9,
    TabDeposit = 10,
    TabItems_11 = 11,
    TabPets_12 = 12,
    TabWithdraw = 13,
    Element14 = 14,
    HandleOwnPetRow = 15,
    HandleOwnPetRow_16 = 16,
    HandleOwnPetRow_17 = 17,
    HandleStoredPetRow = 18,
    HandleStoredPetRow_19 = 19,
    HandleStoredPetRow_20 = 20,
    Element21 = 21,
    HandleVerticalScroll = 22,
    ButtonPreviousPet = 23,
    ButtonNextPet = 24,
    ScrollPets = 25,
    Element26 = 26,
    HandleVerticalScroll_27 = 27,
    ButtonPreviousPet_28 = 28,
    ButtonNextPet_29 = 29,
    ScrollPets_30 = 30,
    HandleAmount = 31,
    HandleAmount_32 = 32,
    Element33 = 33,
    Element34 = 34,
    HandleOwnItems = 35,
    HandleStoredItems = 36,
    DrawCounts = 37,
    HandleSideArea = 38,
};

namespace detail {

// 控件载荷、窗口状态、组件表与原型。


// 回调与内部函数前置声明。

// 原函数：0x004E02B0。
static void WindowItem_BuildStorageDescription(session::ClientSession& session, std::int32_t index, std::int32_t side, const char* text); // IDR01：外部物品32行描述/S32页数生产；正常正文及原回扫顺序保持。

// 原函数：0x004A92D0。
static std::int32_t WindowBank_FocusAmountInput(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 存取数值输入焦点。

// 原函数：0x004A93E0。
static std::int32_t WindowBank_ButtonFirstPage(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 存放第一页请求。

// 原函数：0x004A94A0。
static std::int32_t WindowBank_ButtonSecondPage(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 存放第二页请求。

// 原函数：0x004A9560。
static std::int32_t WindowBank_DrawFirstPageSelection(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unused); // 第一页选中图。

// 原函数：0x004A9580。
static std::int32_t WindowBank_DrawSecondPageSelection(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unused); // 第二页选中图。

// 原函数：0x004A9B00。
static std::int32_t WindowBank_DrawCounts(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unusedState); // 双侧数量和金额。

// 原函数：0x004A95A0。
static std::int32_t WindowBank_TabItems(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 物品页签。

// 原函数：0x004A96D0。
static std::int32_t WindowBank_TabPets(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 宠物页签。

// 原函数：0x004A9820。
static std::int32_t WindowBank_TabDeposit(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 存款页签。

// 原函数：0x004A9990。
static std::int32_t WindowBank_TabWithdraw(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 取款页签。

// 原函数：0x004A9D10。
static std::int32_t WindowBank_HandleOwnItems(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 自有存放物品面板。

// 原函数：0x004AA3D0。
static std::int32_t WindowBank_HandleStoredItems(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // SEP01：完整窗口41外部物品消费，低BYTE/坐标原序与S32 consumed保持。

// 原函数：0x004AA9C0。
static std::int32_t WindowBank_ButtonPreviousPet(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 宠物上一行。

// 原函数：0x004AAA70。
static std::int32_t WindowBank_ButtonNextPet(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 宠物下一行。

// 原函数：0x004AAB20。
static std::int32_t WindowBank_ScrollPets(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 两侧宠物滚轮。

// 原函数：0x004ABB20。
static std::int32_t WindowBank_HandleAmount(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // SDM01：存取原上限/AL确认、发送后fresh金额再清槽/双文本，返回0。

// 原函数：0x004AAEC0。
static std::int32_t WindowBank_HandleOwnPetRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 自有宠物存放行。

// 原函数：0x004AB710。
static std::int32_t WindowBank_HandleStoredPetRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 外部宠物提领行。

// 原函数：0x004A83D0。
static void WindowBank_Release(WindowInstance&);

// 原函数：0x004A9020。
static std::int32_t WindowBank_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x004A9160。
static std::int32_t WindowBank_Draw(WindowInstance& callbackWindow, std::int32_t value);

// 控件载荷、窗口状态、组件表与原型。


static const std::array<std::int32_t, 2> gStorageTitleImages54F4E8 {244390, 244320}; // 原全局：0x0054F4E8。

static const std::array<std::int32_t, 2> gStoragePanelImages54F4F0 {244391, 244321}; // 原全局：0x0054F4F0。

static const std::array<std::int32_t, 2> gStoragePetImages54F4F8 {244392, 244323}; // 原全局：0x0054F4F8。

static const std::array<std::int32_t, 2> gStorageMoneyImages54F500 {244393, 244322}; // 原全局：0x0054F500。

static const std::array<const wchar_t*, 6> gStorageDepositHints57EDD4 {{ // 原全局：0x0057EDD4。
    L"指定金额。",
    L"指定存入金额。",
    L"请指定金额。",
    L"减少一个位数。",
    L"指定全部金额。",
    L"把指定金额归零。",
}};

static const std::array<const wchar_t*, 6> gStorageWithdrawHints57EDEC {{ // 原全局：0x0057EDEC。
    L"指定金额。",
    L"指定提领金额。",
    L"指定金额数量。",
    L"减少一个位数。",
    L"指定全部金额。",
    L"把指定金额归零。",
}};

static WindowGraphicData gWindowGraphic571018 {244390, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571018。

static WindowGraphicData gWindowGraphic571030 {243048, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571030。

static WindowGraphicData gWindowGraphic571048 {243027, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571048。

static WindowGraphicData gWindowGraphic571060 {243021, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571060。

static WindowGraphicData gWindowGraphic571078 {243024, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571078。

static WindowGraphicData gWindowGraphic571090 {243143, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571090。

static WindowGraphicData gWindowGraphic5710A8 {244391, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005710A8。

static WindowGraphicData gWindowGraphic5710C0 {243141, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005710C0。

static WindowGraphicData gWindowGraphic5710D8 {243096, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005710D8。

static WindowGraphicData gWindowGraphic5710F0 {243090, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005710F0。

static WindowGraphicData gWindowGraphic571108 {243093, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571108。

static WindowGraphicData gWindowGraphic571120 {243000, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571120。

static WindowTextPrototype gWindowText571148 { // 原全局：0x00571148。
    {0, 8}, L"",
};

static WindowNumberData gWindowNumber571150 {nullptr, 0, 3, 1, 0}; // 原全局：0x00571150。

static WindowNumberData gWindowNumber571158 {nullptr, 0, 3, 1, 0}; // 原全局：0x00571158。

static std::uint32_t gWindowMouseFlagsD67880 = 0; // 原全局：0x00D67880。

static std::uint32_t gWindowMouseFlagsD6788C = 0; // 原全局：0x00D6788C。

static WindowElementPrototype gWindowElements571160[38] { // 原全局：0x00571160。
    {WindowElementType_Input, 0, 0, 567, 339, 1, {.unusedValue = 0}, &WindowBank_FocusAmountInput, -1, static_cast<ElementId>(WindowBankElementId::FocusAmountInput)},
    {WindowElementType_Graphic, 547, 9, 11, 11, 1, {.graphic = &gWindowGraphic571120}, &WindowBank_ButtonCloseIcon, -1, static_cast<ElementId>(WindowBankElementId::ButtonCloseIcon)},
    {WindowElementType_Graphic, 476, 308, 66, 17, 1, {.graphic = &gWindowGraphic571030}, &WindowBank_ButtonClose, -1, static_cast<ElementId>(WindowBankElementId::ButtonClose)},
    {WindowElementType_Graphic, 26, 307, 24, 19, 1, {.graphic = &gWindowGraphic571030}, &WindowBank_ButtonFirstPage, -1, static_cast<ElementId>(WindowBankElementId::ButtonFirstPage)},
    {WindowElementType_Graphic, 55, 307, 24, 19, 1, {.graphic = &gWindowGraphic571030}, &WindowBank_ButtonSecondPage, -1, static_cast<ElementId>(WindowBankElementId::ButtonSecondPage)},
    {WindowElementType_Graphic, 26, 307, 24, 19, 1, {.graphic = &gWindowGraphic571030}, &WindowBank_DrawFirstPageSelection, -1, static_cast<ElementId>(WindowBankElementId::DrawFirstPageSelection)},
    {WindowElementType_Graphic, 55, 307, 24, 19, 1, {.graphic = &gWindowGraphic571030}, &WindowBank_DrawSecondPageSelection, -1, static_cast<ElementId>(WindowBankElementId::DrawSecondPageSelection)},
    {WindowElementType_Graphic, 298, 264, 80, 15, 1, {.graphic = &gWindowGraphic571048}, &WindowBank_TabItems, -1, static_cast<ElementId>(WindowBankElementId::TabItems)},
    {WindowElementType_Graphic, 383, 264, 80, 15, 1, {.graphic = &gWindowGraphic571060}, &WindowBank_TabPets, -1, static_cast<ElementId>(WindowBankElementId::TabPets)},
    {WindowElementType_Graphic, 469, 264, 80, 15, 1, {.graphic = &gWindowGraphic571078}, &WindowBank_TabDeposit, -1, static_cast<ElementId>(WindowBankElementId::TabDeposit)},
    {WindowElementType_Graphic, 26, 264, 80, 15, 1, {.graphic = &gWindowGraphic571048}, &WindowBank_TabItems, -1, static_cast<ElementId>(WindowBankElementId::TabItems_11)},
    {WindowElementType_Graphic, 111, 264, 80, 15, 1, {.graphic = &gWindowGraphic571060}, &WindowBank_TabPets, -1, static_cast<ElementId>(WindowBankElementId::TabPets_12)},
    {WindowElementType_Graphic, 197, 264, 80, 15, 1, {.graphic = &gWindowGraphic571078}, &WindowBank_TabWithdraw, -1, static_cast<ElementId>(WindowBankElementId::TabWithdraw)},
    {WindowElementType_Text, 478, 328, 80, 15, 1, {.text = &gWindowText571148}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBankElementId::Element14)},
    {WindowElementType_Graphic, 297, 53, 240, 69, 1, {.graphic = &gWindowGraphic5710C0}, &WindowBank_HandleOwnPetRow, -1, static_cast<ElementId>(WindowBankElementId::HandleOwnPetRow)},
    {WindowElementType_Graphic, 297, 122, 240, 69, 1, {.graphic = &gWindowGraphic5710C0}, &WindowBank_HandleOwnPetRow, -1, static_cast<ElementId>(WindowBankElementId::HandleOwnPetRow_16)},
    {WindowElementType_Graphic, 297, 191, 240, 69, 1, {.graphic = &gWindowGraphic5710C0}, &WindowBank_HandleOwnPetRow, -1, static_cast<ElementId>(WindowBankElementId::HandleOwnPetRow_17)},
    {WindowElementType_Graphic, 25, 53, 240, 69, 1, {.graphic = &gWindowGraphic5710C0}, &WindowBank_HandleStoredPetRow, -1, static_cast<ElementId>(WindowBankElementId::HandleStoredPetRow)},
    {WindowElementType_Graphic, 25, 122, 240, 69, 1, {.graphic = &gWindowGraphic5710C0}, &WindowBank_HandleStoredPetRow, -1, static_cast<ElementId>(WindowBankElementId::HandleStoredPetRow_19)},
    {WindowElementType_Graphic, 25, 191, 240, 69, 1, {.graphic = &gWindowGraphic5710C0}, &WindowBank_HandleStoredPetRow, -1, static_cast<ElementId>(WindowBankElementId::HandleStoredPetRow_20)},
    {WindowElementType_Graphic, 538, 65, 0, 14, 1, {.graphic = &gWindowGraphic5710D8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBankElementId::Element21)},
    {WindowElementType_MouseArea, 538, 65, 11, 183, 1, {.mouseFlags = &gWindowMouseFlagsD67880}, &WindowElement_HandleVerticalScroll, -1, static_cast<ElementId>(WindowBankElementId::HandleVerticalScroll)},
    {WindowElementType_Graphic, 538, 55, 11, 11, 1, {.graphic = &gWindowGraphic5710F0}, &WindowBank_ButtonPreviousPet, -1, static_cast<ElementId>(WindowBankElementId::ButtonPreviousPet)},
    {WindowElementType_Graphic, 538, 247, 11, 11, 1, {.graphic = &gWindowGraphic571108}, &WindowBank_ButtonNextPet, -1, static_cast<ElementId>(WindowBankElementId::ButtonNextPet)},
    {WindowElementType_EventArea, 286, 27, 273, 280, 1, {.unusedValue = 0}, &WindowBank_ScrollPets, -1, static_cast<ElementId>(WindowBankElementId::ScrollPets)},
    {WindowElementType_Graphic, 266, 65, 0, 14, 1, {.graphic = &gWindowGraphic5710D8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBankElementId::Element26)},
    {WindowElementType_MouseArea, 266, 65, 11, 183, 1, {.mouseFlags = &gWindowMouseFlagsD6788C}, &WindowElement_HandleVerticalScroll, -1, static_cast<ElementId>(WindowBankElementId::HandleVerticalScroll_27)},
    {WindowElementType_Graphic, 266, 55, 11, 11, 1, {.graphic = &gWindowGraphic5710F0}, &WindowBank_ButtonPreviousPet, -1, static_cast<ElementId>(WindowBankElementId::ButtonPreviousPet_28)},
    {WindowElementType_Graphic, 266, 247, 11, 11, 1, {.graphic = &gWindowGraphic571108}, &WindowBank_ButtonNextPet, -1, static_cast<ElementId>(WindowBankElementId::ButtonNextPet_29)},
    {WindowElementType_EventArea, 14, 27, 273, 280, 1, {.unusedValue = 0}, &WindowBank_ScrollPets, -1, static_cast<ElementId>(WindowBankElementId::ScrollPets_30)},
    {WindowElementType_EventArea, 375, 135, 106, 85, 1, {.unusedValue = 0}, &WindowBank_HandleAmount, -1, static_cast<ElementId>(WindowBankElementId::HandleAmount)},
    {WindowElementType_EventArea, 103, 135, 106, 85, 1, {.unusedValue = 0}, &WindowBank_HandleAmount, -1, static_cast<ElementId>(WindowBankElementId::HandleAmount_32)},
    {WindowElementType_Number, 465, 115, 0, 0, 1, {.number = &gWindowNumber571150}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBankElementId::Element33)},
    {WindowElementType_Number, 193, 115, 0, 0, 1, {.number = &gWindowNumber571158}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBankElementId::Element34)},
    {WindowElementType_Graphic, 286, 27, 273, 280, 1, {.graphic = &gWindowGraphic571090}, &WindowBank_HandleOwnItems, -1, static_cast<ElementId>(WindowBankElementId::HandleOwnItems)},
    {WindowElementType_Graphic, 14, 27, 273, 280, 1, {.graphic = &gWindowGraphic5710A8}, &WindowBank_HandleStoredItems, -1, static_cast<ElementId>(WindowBankElementId::HandleStoredItems)},
    {WindowElementType_Graphic, 0, 0, 0, 0, 1, {.graphic = &gWindowGraphic571018}, &WindowBank_DrawCounts, -1, static_cast<ElementId>(WindowBankElementId::DrawCounts)},
    {WindowElementType_EventArea, 571, 7, 18, 78, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowBankElementId::HandleSideArea)},
};

// 原型：窗口41；原全局：0x0054EB10。
WindowPrototype gWindowPrototypeBank {0, 4, 20, 25, 567, 339, 0x80010101u, 38, gWindowElements571160, &WindowBank_Update, &WindowBank_Draw, &WindowBank_Release}; // 41: 54EB10

// 窗口函数实现。

// IDR01：原4E02B0完整83条；32行提取、仅行首清零及从last前一行回扫/S32页数发布保持。
// 原函数：0x004E02B0。
static void WindowItem_BuildStorageDescription(
    session::ClientSession& session,
    const std::int32_t index, const std::int32_t side, const char* const text)
{
    auto& storage = session.UiFrame().native.storage;
    auto* const record = &storage.groups[side].items[index];
    auto& rows = record->description;
    std::int32_t last = -1;
    for (std::int32_t line = 0; line < 32; ++line) {
        char row[3072]{};
        if (input::ExtractLegacyLine_503AB0(row, 3072, text, line, 32, true) != 0) {
            rows[line] = cg::text::FromGbkWide(row);
            last = line;
        } else {
            rows[line].clear();
        }
    }
    // 原回扫从最后成功行的前一行开始，空行不清整行残留。
    while (last > 0 && rows[last - 1].empty()) {
        --last;
    }
    record->pages = last < 0 ? std::int32_t{0} : last / 8 + 1;
}

// 原函数：0x004AAB70。
void WindowBank_DrawOwnPetTooltip(
    session::ClientSession& session,
    const std::int16_t x, const std::int16_t y, const std::int32_t index,
    const std::uint8_t textLayer)
{
    world::PetRuntimeRecord& pet = (*session.WorldScene().petRecords)[index];
    if (pet.used == 0) {
        return;
    }
    constexpr std::int8_t color = std::bit_cast<std::int8_t>(std::uint8_t{138});
    static_cast<void>(render::ClearTextQueueTail_456D50(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, textLayer, 13, 0, L"", 0, 0));
    const wchar_t* const name =
        !pet.name6BD.empty() ? pet.name6BD.data() : pet.name6AC.data();
    static_cast<void>(render::DrawText_456780(
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 45)),
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 5)),
        textLayer, 13, color, name, 0, 0));
    std::wstring buffer;
    const auto drawNumber = [&](const std::int32_t value, const std::wstring_view format,
                                const std::int32_t dx, const std::int32_t dy) {
        cg::text::FormatTo(buffer, format, value);
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + dx)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + dy)),
            textLayer, 13, color, buffer, 0, 0));
    };
    drawNumber(pet.value08, L"{:3}", 35, 22);
    const std::int16_t tribe = std::bit_cast<std::int16_t>(pet.value04);
    if (tribe >= 0 && tribe < 20) {
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 100)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 22)),
            textLayer, 13, color, gTribeNames57CB54[tribe], 0, 0));
    }
    drawNumber(static_cast<std::int32_t>(pet.values0C[1]), L"{:4}", 210, 5);
    drawNumber(static_cast<std::int32_t>(pet.values0C[3]), L"{:4}", 210, 22);
    drawNumber(pet.values70[0], L"{:3}", 95, 40);
    drawNumber(pet.values70[1], L"{:3}", 155, 40);
    drawNumber(pet.values70[2], L"{:3}", 215, 40);
    drawNumber(pet.values70[3], L"{:3}", 95, 55);
    drawNumber(pet.values70[4], L"{:3}", 155, 55);
    drawNumber(pet.values70[10], L"{:3}", 215, 55);
    drawNumber(pet.value6A4, L"{:2}", 45, 55);
}

// 原函数：0x004AB400。
void WindowBank_DrawStoredPetTooltip(
    session::ClientSession& session,
    const std::int16_t x, const std::int16_t y, const std::int32_t index,
    const std::uint8_t textLayer)
{
    auto& storage = session.UiFrame().native.storage;
    const auto* const record = &storage.pets[index];
    std::uint16_t used = record->used;
    if (used == 0) {
        return;
    }
    constexpr std::int8_t color = std::bit_cast<std::int8_t>(std::uint8_t{138});
    static_cast<void>(render::ClearTextQueueTail_456D50(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, textLayer, 13, color, L"", 0, 0));
    static_cast<void>(render::DrawText_456780(
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 45)),
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 5)),
        textLayer, 13, color, record->name, 0, 0));
    std::wstring buffer;
    const auto drawNumber = [&](const std::int32_t value, const std::wstring_view format,
                                const std::int32_t dx, const std::int32_t dy) {
        cg::text::FormatTo(buffer, format, value);
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + dx)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + dy)),
            textLayer, 13, color, buffer, 0, 0));
    };
    drawNumber(record->level, L"{:3}", 35, 22);
    std::int16_t tribe = static_cast<std::int16_t>(record->tribe);
    if (tribe >= 0 && tribe < 20) {
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 100)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 22)),
            textLayer, 13, color, gTribeNames57CB54[tribe], 0, 0));
    }
    drawNumber(record->maxHp, L"{:4}", 210, 5);
    drawNumber(record->maxFp, L"{:4}", 210, 22);
    drawNumber(record->combatStats[0], L"{:3}", 95, 40);
    drawNumber(record->combatStats[1], L"{:3}", 155, 40);
    drawNumber(record->combatStats[2], L"{:3}", 215, 40);
    drawNumber(record->combatStats[3], L"{:3}", 95, 55);
    drawNumber(record->combatStats[4], L"{:3}", 155, 55);
    drawNumber(record->combatValue44, L"{:3}", 215, 55);
    drawNumber(record->value58, L"{:2}", 45, 55);
}

// 原函数：0x004A83A0。
WindowInstance* WindowBank_Open(
    session::ClientSession& session,
    const std::int32_t kind, const std::int32_t value14, const std::int32_t userState)
{
    WindowRuntime_States(session)[WindowId_Bank].value10 = static_cast<std::uint32_t>(kind);
    WindowInstance* const window = WindowRuntime_Open(session, WindowId_Bank);
    WindowRuntime_States(session)[WindowId_Bank].window = window;
    WindowRuntime_States(session)[WindowId_Bank].value14 = static_cast<std::uint32_t>(value14);
    WindowRuntime_States(session)[WindowId_Bank].userState.value = static_cast<std::uint32_t>(userState);
    return window;
}

// 原函数：0x004A83D0。
static void WindowBank_Release(WindowInstance& releasedWindow)
{
    auto& npcDialog = releasedWindow.ownerSession->WorldScene().npcDialog;
    auto& inputs = releasedWindow.ownerSession->UiFrame().native.inputs;
    const std::uint32_t kind = WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Bank].value10;
    if ((kind == 0 && npcDialog.type == 23)
        || (kind == 1 && npcDialog.type == 33)) {
        npcDialog.type = -1;
    }
    std::wstring buffer;
    buffer = input::EscapeTextAndNotify(L"C", 255);
    const std::int32_t userState = std::bit_cast<std::int32_t>(WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Bank].userState.value);
    const std::int32_t value14 = std::bit_cast<std::int32_t>(WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Bank].value14);
    const std::int32_t y =
        static_cast<std::int32_t>(releasedWindow.ownerSession->WorldScene().map.crypt->playerY);
    const std::int32_t x =
        static_cast<std::int32_t>(releasedWindow.ownerSession->WorldScene().map.crypt->playerX);
    static_cast<void>(releasedWindow.ownerSession->Connection().SendDialogResponse(x, y, value14, userState, 0, buffer));
    WindowInstance* const numberWindow = WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Quantity].window;
    if (numberWindow != nullptr && WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Quantity].value20 == 41) {
        numberWindow->state |= 0x8000u;
    }
    if (input::IsCurrentContext_503E40(*releasedWindow.ownerSession, nullptr)) {
        input::SetContext_44B330(*releasedWindow.ownerSession, &inputs.chat);
    }
}

// 原函数：0x004A9020。
static std::int32_t WindowBank_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    auto& npcDialog = callbackWindow.ownerSession->WorldScene().npcDialog;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    if (value == -1) {
        if (auto* const element = currentWindow->FindElementById(WindowBankElementId::Element33); element) {
            element->data.number->text = &storage.amountTexts[0];
        }
        if (auto* const element = currentWindow->FindElementById(WindowBankElementId::Element34); element) {
            element->data.number->text = &storage.amountTexts[1];
        }
        auto* const drawCountsElement = currentWindow->FindElementById(WindowBankElementId::DrawCounts);
        if (drawCountsElement) {
            auto* const title = drawCountsElement->data.graphic;
            title->imageNo = gStorageTitleImages54F4E8[WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10];
        }
        WindowInstance* const initialWindow = currentWindow;
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value28 = 0;
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value24 = 0;
        auto* const handleOwnItemsElement = initialWindow->FindElementById(WindowBankElementId::HandleOwnItems);
        if (handleOwnItemsElement) {
            auto* const ownPanel = handleOwnItemsElement->data.graphic;
            ownPanel->imageNo = 243143;
        }
        auto* const handleStoredItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems);
        if (handleStoredItemsElement) {
            auto* const otherPanel = handleStoredItemsElement->data.graphic;
            otherPanel->imageNo = gStoragePanelImages54F4F0[WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10];
        }
        for (std::int32_t index = 14; index < 34; ++index) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index)); indexedElement) indexedElement->visible = 0;
        }
        if (auto* const element14 = currentWindow->FindElementById(WindowBankElementId::Element14); element14) element14->visible = 0;
    }
    if (WindowProfile_CheckDistance(*callbackWindow.ownerSession, 1, 1) != 0) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10 == 0 && npcDialog.type != 23) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10 == 1 && npcDialog.type != 33) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    storage.value = 0;
    WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C = 0xFFFFFFFFu;
    return 1;
}

// SPD01：原4A9160完整114条；两滚动flags只读BYTE，金额/预览/鼠标RNG原序及所有绘制返回1保持。
// 原函数：0x004A9160。
static std::int32_t WindowBank_Draw(WindowInstance& callbackWindow, const std::int32_t)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    std::wstring buffer;
    cg::text::FormatTo(buffer, L"{:10}", storage.value);
    auto* const element14 = currentWindow->FindElementById(WindowBankElementId::Element14);
    if (element14) {
        auto* const text = element14->data.text;
        text->text = buffer;
    }
    auto* elementsWindow = currentWindow;
    auto* const handleVerticalScrollElement = elementsWindow->FindElementById(WindowBankElementId::HandleVerticalScroll);
    if (handleVerticalScrollElement) {
        const auto* const firstScroll = handleVerticalScrollElement->data.mouse;
        if ((*reinterpret_cast<const unsigned char*>(&firstScroll->flags) & 1u) != 0) {
            auto* const handleVerticalScrollElement2 = elementsWindow->FindElementById(WindowBankElementId::HandleVerticalScroll);
            if (handleVerticalScrollElement2) {
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value24 = static_cast<std::uint32_t>(WindowScroll_ReadPosition(handleVerticalScrollElement2, 2));
            }
        }
    }
    elementsWindow = currentWindow;
    auto* const handleVerticalScroll_27Element = elementsWindow->FindElementById(WindowBankElementId::HandleVerticalScroll_27);
    if (handleVerticalScroll_27Element) {
        const auto* const secondScroll = handleVerticalScroll_27Element->data.mouse;
        if ((*reinterpret_cast<const unsigned char*>(&secondScroll->flags) & 1u) != 0) {
            auto* const handleVerticalScroll_27Element2 = elementsWindow->FindElementById(WindowBankElementId::HandleVerticalScroll_27);
            if (handleVerticalScroll_27Element2) {
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value28 = static_cast<std::uint32_t>(WindowScroll_ReadPosition(handleVerticalScroll_27Element2, 2));
            }
        }
    }
    const std::int32_t preview = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C);
    if (preview >= 0) {
        if (preview >= 200) {
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C = static_cast<std::uint32_t>(preview - 200);
            const bool left = (callbackWindow.ownerSession->UiFrame().mouse.state->mouseX < 320);
            const std::int32_t x = left ? 413 : 0;
            const std::int32_t index =
                std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C);
            if (index < 100) {
                static_cast<void>(WindowTrade_DrawOwnPetTooltip(*callbackWindow.ownerSession, x, 0, index, true));
            } else {
                const std::uint8_t externalIndex = static_cast<std::uint8_t>(
                    static_cast<std::uint8_t>(index) - 100);
                static_cast<void>(WindowTrade_DrawRemotePetTooltip(*callbackWindow.ownerSession, x, 0, externalIndex));
            }
        } else {
            const std::int32_t page = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20);
            if (preview >= 100) {
                static_cast<void>(WindowItem_DrawDescriptionTooltip(*callbackWindow.ownerSession, preview - 100, page));
            } else {
                static_cast<void>(WindowItem_DrawEquipmentTooltip(*callbackWindow.ownerSession, preview, page));
            }
        }
    }
    WindowRuntime_DrawCurrent(callbackWindow);
    return 1;
}

// 原函数：0x004A92D0。
static std::int32_t WindowBank_FocusAmountInput(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* elementsWindow = currentWindow;
    auto* const handleAmountElement = elementsWindow->FindElementById(WindowBankElementId::HandleAmount);
    auto* const handleAmount_32Element = elementsWindow->FindElementById(WindowBankElementId::HandleAmount_32);
    if (handleAmountElement && handleAmount_32Element) {
        if (handleAmountElement->visible == 0 && handleAmount_32Element->visible == 0) {
            if (callbackWindow.ownerSession->UiFrame().inputState.currentContext == &inputs.storageAmount) {
                static_cast<void>(WindowChat_RestoreInput(*callbackWindow.ownerSession));
            }
            return 0;
        }
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        WindowInstance* const window = WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].window;
        static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &inputs.storagePrototype, 0, -100, 0));
        input::SetContext_44B330(*callbackWindow.ownerSession, &inputs.storageAmount);
        auto* const focusAmountInputElement = window ? window->FindElementById(WindowBankElementId::FocusAmountInput) : nullptr;
        if (focusAmountInputElement) {
            callbackWindow.ownerSession->UiFrame().native.pointer.focusedElementData = focusAmountInputElement->data.input;
        }
        if (auto* const focusAmountInputElement2 = window ? window->FindElementById(WindowBankElementId::FocusAmountInput) : nullptr; focusAmountInputElement2) focusAmountInputElement2->data.input->context = &inputs.storageAmount;
    }
    return 0;
}

// 原函数：0x004A93E0。
static std::int32_t WindowBank_ButtonFirstPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* elementsWindow = currentWindow;
    auto* const graphicElement = elementsWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    if (business.valueD67618 == 0) {
        if (auto* const buttonFirstPageElement = elementsWindow->FindElementById(WindowBankElementId::ButtonFirstPage); buttonFirstPageElement) buttonFirstPageElement->visible = 0;
        if (auto* const buttonSecondPageElement = currentWindow->FindElementById(WindowBankElementId::ButtonSecondPage); buttonSecondPageElement) buttonSecondPageElement->visible = 1;
    }
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"请选择银行分页";
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        business.valueD67618 = 0;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        static_cast<void>(callbackWindow.ownerSession->Connection().SelectBankPageRequest(1));
    }
    if (graphic) graphic->imageNo = 243173;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243175;
    }
    return 0;
}

// 原函数：0x004A94A0。
static std::int32_t WindowBank_ButtonSecondPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* elementsWindow = currentWindow;
    auto* const graphicElement = elementsWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    if (business.valueD67618 == 1) {
        if (auto* const buttonFirstPageElement = elementsWindow->FindElementById(WindowBankElementId::ButtonFirstPage); buttonFirstPageElement) buttonFirstPageElement->visible = 1;
        if (auto* const buttonSecondPageElement = currentWindow->FindElementById(WindowBankElementId::ButtonSecondPage); buttonSecondPageElement) buttonSecondPageElement->visible = 0;
    }
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"请选择银行分页";
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        business.valueD67618 = 1;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        static_cast<void>(callbackWindow.ownerSession->Connection().SelectBankPageRequest(2));
    }
    if (graphic) graphic->imageNo = 243176;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243178;
    }
    return 0;
}

// 原函数：0x004A9560。
static std::int32_t WindowBank_DrawFirstPageSelection(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->data.graphic->imageNo = 243174;
    return 0;
}

// 原函数：0x004A9580。
static std::int32_t WindowBank_DrawSecondPageSelection(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->data.graphic->imageNo = 243177;
    return 0;
}

// 原函数：0x004A95A0。
static std::int32_t WindowBank_TabItems(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"存放物品。";
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        auto* const handleOwnItemsElement = window->FindElementById(WindowBankElementId::HandleOwnItems);
        if (handleOwnItemsElement) {
            const auto* const panel = handleOwnItemsElement->data.graphic;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, panel->imageNo == 243143 ? 55 : 51, 320));
        }
        if (auto* const handleOwnItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement2) handleOwnItemsElement2->data.graphic->imageNo = 243143;
        auto* const handleStoredItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems);
        if (handleStoredItemsElement) {
            auto* const external = handleStoredItemsElement->data.graphic;
            external->imageNo = gStoragePanelImages54F4F0[WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10];
        }
        for (std::int32_t element = 14; element < 34; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
        if (auto* const handleOwnItemsElement3 = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement3) handleOwnItemsElement3->mouseCallback = WindowBank_HandleOwnItems;
        if (auto* const handleStoredItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems); handleStoredItemsElement2) handleStoredItemsElement2->mouseCallback = WindowBank_HandleStoredItems;
    }
    if (graphic) graphic->imageNo = 243027;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243029;
    }
    auto* const handleOwnItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems);
    if (handleOwnItemsElement) {
        if (handleOwnItemsElement->data.graphic->imageNo == 243143) {
            if (graphic) graphic->imageNo = 243028;
        }
    }
    return 0;
}

// 原函数：0x004A96D0。
static std::int32_t WindowBank_TabPets(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"存放宠物。";
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        auto* const handleOwnItemsElement = window->FindElementById(WindowBankElementId::HandleOwnItems);
        if (handleOwnItemsElement) {
            const auto* const panel = handleOwnItemsElement->data.graphic;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, panel->imageNo == 243145 ? 55 : 51, 320));
        }
        if (auto* const handleOwnItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement2) handleOwnItemsElement2->data.graphic->imageNo = 243145;
        auto* const handleStoredItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems);
        if (handleStoredItemsElement) {
            auto* const external = handleStoredItemsElement->data.graphic;
            external->imageNo = gStoragePetImages54F4F8[WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10];
        }
        for (std::int32_t element = 14; element < 34; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
        for (std::int32_t element = 14; element <= 29; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 1;
        }
        if (auto* const handleOwnItemsElement3 = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement3) handleOwnItemsElement3->mouseCallback = WindowElement_NoOp;
        if (auto* const handleStoredItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems); handleStoredItemsElement2) handleStoredItemsElement2->mouseCallback = WindowElement_NoOp;
    }
    if (graphic) graphic->imageNo = 243021;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243023;
    }
    auto* const handleOwnItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems);
    if (handleOwnItemsElement) {
        if (handleOwnItemsElement->data.graphic->imageNo == 243145) {
            if (graphic) graphic->imageNo = 243022;
        }
    }
    return 0;
}

// 原函数：0x004A9820。
static std::int32_t WindowBank_TabDeposit(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"存放金钱。";
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        auto* const handleAmountElement = window->FindElementById(WindowBankElementId::HandleAmount);
        if (handleAmountElement) {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, handleAmountElement->visible != 0 ? 55 : 51, 320));
        }
        if (auto* const handleOwnItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement) handleOwnItemsElement->data.graphic->imageNo = 243144;
        auto* const handleStoredItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems);
        if (handleStoredItemsElement) {
            auto* const external = handleStoredItemsElement->data.graphic;
            external->imageNo = gStorageMoneyImages54F500[WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10];
        }
        for (std::int32_t element = 14; element < 34; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
        if (auto* const handleAmountElement2 = currentWindow->FindElementById(WindowBankElementId::HandleAmount); handleAmountElement2) handleAmountElement2->visible = 1;
        if (auto* const element33 = currentWindow->FindElementById(WindowBankElementId::Element33); element33) element33->visible = 1;
        if (auto* const element34 = currentWindow->FindElementById(WindowBankElementId::Element34); element34) element34->visible = 1;
        if (auto* const handleOwnItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement2) handleOwnItemsElement2->mouseCallback = WindowElement_NoOp;
        if (auto* const handleStoredItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems); handleStoredItemsElement2) handleStoredItemsElement2->mouseCallback = WindowElement_NoOp;
        if (auto* const handleAmountElement3 = currentWindow->FindElementById(WindowBankElementId::HandleAmount); handleAmountElement3) handleAmountElement3->state = 0;
        static_cast<void>(WindowBank_FocusAmountInput(callbackWindow, NativeElementKey(0), 2));
    }
    if (graphic) graphic->imageNo = 243024;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243026;
    }
    auto* const handleAmountElement = currentWindow->FindElementById(WindowBankElementId::HandleAmount);
    if (handleAmountElement) {
        if (handleAmountElement->visible != 0) {
            if (graphic) graphic->imageNo = 243025;
        }
    }
    return 0;
}

// 原函数：0x004A9990。
static std::int32_t WindowBank_TabWithdraw(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"提领金钱。";
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        auto* const handleAmount_32Element = window->FindElementById(WindowBankElementId::HandleAmount_32);
        if (handleAmount_32Element) {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, handleAmount_32Element->visible != 0 ? 55 : 51, 320));
        }
        if (auto* const handleOwnItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement) handleOwnItemsElement->data.graphic->imageNo = 243144;
        auto* const handleStoredItemsElement = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems);
        if (handleStoredItemsElement) {
            auto* const external = handleStoredItemsElement->data.graphic;
            external->imageNo = gStorageMoneyImages54F500[WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10];
        }
        for (std::int32_t element = 14; element < 34; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
        if (auto* const handleAmount_32Element2 = currentWindow->FindElementById(WindowBankElementId::HandleAmount_32); handleAmount_32Element2) handleAmount_32Element2->visible = 1;
        if (auto* const element33 = currentWindow->FindElementById(WindowBankElementId::Element33); element33) element33->visible = 1;
        if (auto* const element34 = currentWindow->FindElementById(WindowBankElementId::Element34); element34) element34->visible = 1;
        if (auto* const handleOwnItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleOwnItems); handleOwnItemsElement2) handleOwnItemsElement2->mouseCallback = WindowElement_NoOp;
        if (auto* const handleStoredItemsElement2 = currentWindow->FindElementById(WindowBankElementId::HandleStoredItems); handleStoredItemsElement2) handleStoredItemsElement2->mouseCallback = WindowElement_NoOp;
        if (auto* const handleAmount_32Element3 = currentWindow->FindElementById(WindowBankElementId::HandleAmount_32); handleAmount_32Element3) handleAmount_32Element3->state = 0;
        static_cast<void>(WindowBank_FocusAmountInput(callbackWindow, NativeElementKey(0), 2));
    }
    if (graphic) graphic->imageNo = 243024;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243026;
    }
    auto* const handleAmount_32Element = currentWindow->FindElementById(WindowBankElementId::HandleAmount_32);
    if (handleAmount_32Element) {
        if (handleAmount_32Element->visible != 0) {
            if (graphic) graphic->imageNo = 243025;
        }
    }
    return 0;
}

// 原函数：0x004A9D10。
static std::int32_t WindowBank_HandleOwnItems(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    render::GraphicDescriptor16 descriptor {};
    render::GraphicDescriptor16 dimmed {};
    const std::uint32_t color = 0xFFFFFFFFu;
    const std::uint32_t dimmedColor = 0x80FFFFFFu;
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    dimmed.color = dimmedColor;
    dimmed.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    const auto* const occupancy = reinterpret_cast<const unsigned char*>(inventory.slotUseCounts.data());
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 2) {
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
        consumed = 1;
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t dropX = WindowDrag_ReadX(*callbackWindow.ownerSession);
        const std::int32_t dropY = WindowDrag_ReadY(*callbackWindow.ownerSession);
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        const WindowInstance* const window = currentWindow;
        for (std::int32_t position = 0; position < 20; ++position) {
            if (occupancy[position + 8] != 0) {
                continue;
            }
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t left = element.x + 50 * (position % 5) + window->x + 13;
                const std::int32_t top = element.y + 52 * (position / 5) + window->y + 26;
                if (dropX >= left + 48 || left > dropX || dropY >= top + 48 || top > dropY) {
                    continue;
                }
            }
            if (source != position + 8) {
                WindowItem_RequestTransfer(*callbackWindow.ownerSession, 41, index, source, position + 8);
            }
            break;
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    std::int32_t hovered = -1;
    if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        for (std::int32_t position = 0; position < 20; ++position) {
            if (occupancy[position + 8] != 0) {
                continue;
            }
            const WindowInstance* const window = currentWindow;
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t left = element.x + 50 * (position % 5) + window->x + 13;
                const std::int32_t top = element.y + 52 * (position / 5) + window->y + 26;
                if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, left, top, left + 48, top + 48, -1) != 0) {
                    hovered = position;
                    break;
                }
            }
        }
    }
    if ((events & MouseFlag_Hover) != 0 && hovered >= 0
        && callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
        if ((callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].flags & 0x60u) != 0) {
            uiFrame.hoverText = L"此物品无法存放。";
        } else {
            uiFrame.hoverText = L"用滑鼠拖放来存放物品。";
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) != 0 && (events & MouseFlag_Dragging) != 0 && WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) >= 100
        && callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0
        && (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].flags & 0x60u) != 0) {
        hovered = -1;
    }
    if (storage.bankOwnHover != hovered) {
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20 = 0;
    }
    storage.bankOwnHover = hovered;
    if (hovered >= 0 && (platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_LDblClick) != 0) {
        if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 41 || WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 0) {
            static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            std::int32_t target = 0;
            for (; target < 20; ++target) {
                std::uint16_t used = storage.groups[0].items[target].used;
                if (used == 0) {
                    break;
                }
            }
            if (target >= 20 || callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used == 0) {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
            } else {
                WindowItem_RequestTransfer(*callbackWindow.ownerSession, 41, index, hovered + 8, target + 100);
            }
        }
        consumed = 1;
    } else if ((events & MouseFlag_Hover) != 0 && hovered >= 0) {
        if ((events & MouseFlag_LDownEvent) != 0) {
            if (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
                static_cast<void>(WindowItemDrag_Start(*callbackWindow.ownerSession, hovered + 8, 1));
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            }
            consumed = 1;
        }
        if ((platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_RDown) != 0) {
            if (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
                std::int32_t page = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20);
                const std::int32_t pages = callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].pages;
                ++page;
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20 = static_cast<std::uint32_t>(page);
                if (page >= pages) {
                    WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20 = 0;
                }
            }
            consumed = 1;
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 2) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source >= 8) {
            const WindowInstance* const window = currentWindow;
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t left = element.x + 50 * ((source - 8) % 5) + window->x + 13;
                const std::int32_t top = element.y + 52 * ((source - 8) / 5) + window->y + 26;
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(left + 2), static_cast<std::uint16_t>(top + 2),
                    static_cast<std::uint16_t>(left + 46), static_cast<std::uint16_t>(top + 46),
                    223, 254, 0);
            }
        }
    }
    if (hovered >= 0) {
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t left = element.x + 50 * (hovered % 5) + window->x + 13;
            const std::int32_t top = element.y + 52 * (hovered / 5) + window->y + 26;
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top),
                static_cast<std::uint16_t>(left + 48), static_cast<std::uint16_t>(top + 48),
                223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
        }
        if (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C = static_cast<std::uint32_t>(hovered + 8);
            if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 2 && WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) >= 100) {
                ++storage.value;
            }
        }
    }
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    static_cast<void>(render::DrawText_456780(
        0, 0, 3, 1, 0, L"", 0, 0));
    descriptor.color = color;
    std::wstring buffer;
    for (std::int32_t position = 0; position < 20; ++position) {
        const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[position + 8];
        if (item.used == 0) {
            continue;
        }
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t x = element.x + 50 * (position % 5) + window->x + 37;
            const std::int32_t y = element.y + 52 * (position / 5) + window->y + 51;
            if ((item.flags & 0x60u) != 0) {
                static_cast<void>(cg::render::DrawGraphic(x, y, 223, 23040, 0, nullptr));
            }
            if (occupancy[position + 8] != 0) {
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(x - 24), static_cast<std::uint16_t>(y - 24),
                    static_cast<std::uint16_t>(x + 24), static_cast<std::uint16_t>(y + 24),
                    223, 249, 0);
                static_cast<void>(cg::render::DrawGraphic(x, y, 223, item.imageNo, 0, &dimmed));
            } else {
                static_cast<void>(cg::render::DrawGraphic(x, y, 223, item.imageNo, 0, &descriptor));
            }
            const std::int32_t count = item.count;
            if (count > 0) {
                cg::text::FormatTo(buffer, L"{:3}", count);
                static_cast<void>(render::DrawText_456780(
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x - 3)),
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 7)),
                    3, 1, 1, buffer, 0, 0));
            }
        }
    }
    return consumed;
}

// SEP01：原4AA3D0完整478条；flags只读低BYTE，坐标按原S32取样序，窗口41转移/翻页/数量显示保持。
// 原函数：0x004AA3D0。
static std::int32_t WindowBank_HandleStoredItems(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    render::GraphicDescriptor16 descriptor {};
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && (WindowDrag_ReadKind(*callbackWindow.ownerSession) != 2 || WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) < 8)) {
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t dropX = WindowDrag_ReadX(*callbackWindow.ownerSession);
        const std::int32_t dropY = WindowDrag_ReadY(*callbackWindow.ownerSession);
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t elementX = element.x;
            const std::int32_t windowX = window->x;
            const std::int32_t windowY = window->y;
            const std::int32_t elementY = element.y;
            for (std::int32_t position = 0; position < 20; ++position) {
                const std::int32_t left = windowX + 50 * (position % 5) + elementX + 13;
                const std::int32_t top = windowY + 52 * (position / 5) + elementY + 26;
                if (dropX >= left + 48 || left > dropX || dropY >= top + 48 || top > dropY) {
                    continue;
                }
                if (source != position + 100
                    && (source >= 100 || (*reinterpret_cast<const unsigned char*>(
                        &callbackWindow.ownerSession->WorldScene().playerItems[source].flags) & 0x60u) == 0)) {
                    WindowItem_RequestTransfer(*callbackWindow.ownerSession, 41, index, source, position + 100);
                }
                break;
            }
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    std::int32_t hovered = -1;
    if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        for (std::int32_t position = 0; position < 20; ++position) {
            const WindowInstance* const window = currentWindow;
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t elementX = element.x;
                const std::int32_t windowX = window->x;
                const std::int32_t left = elementX + 50 * (position % 5) + windowX + 13;
                const std::int32_t elementY = element.y;
                const std::int32_t windowY = window->y;
                const std::int32_t top = elementY + 52 * (position / 5) + windowY + 26;
                if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, left, top, left + 48, top + 48, -1) != 0) {
                    hovered = position;
                    break;
                }
            }
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) != 0 && (events & MouseFlag_Dragging) != 0) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source < 100 && (*reinterpret_cast<const unsigned char*>(
                    &callbackWindow.ownerSession->WorldScene().playerItems[source].flags) & 0x60u) != 0) {
            hovered = -1;
        }
    }
    if ((events & MouseFlag_Hover) != 0 && hovered >= 0) {
        std::uint16_t used = storage.groups[0].items[hovered].used;
        if (used != 0) {
            uiFrame.hoverText = L"用滑鼠拖放来提领物品。";
        }
    }
    if (storage.bankExternalHover != hovered) {
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20 = 0;
    }
    storage.bankExternalHover = hovered;
    if (hovered >= 0 && (platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_LDblClick) != 0) {
        if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 41 || WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 0) {
            static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            std::int32_t target = 0;
            while (target < 20 && callbackWindow.ownerSession->WorldScene().playerItems[target + 8].used != 0) {
                ++target;
            }
            if (target >= 20) {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
            } else {
                std::uint16_t used = storage.groups[0].items[hovered].used;
                if (used == 0) {
                    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
                } else {
                    WindowItem_RequestTransfer(*callbackWindow.ownerSession, 41, index, hovered + 100, target + 8);
                }
            }
        }
        consumed = 1;
    } else if ((events & MouseFlag_Hover) != 0 && hovered >= 0) {
        const auto* const record = &storage.groups[0].items[hovered];
        if ((events & MouseFlag_LDownEvent) != 0) {
            std::uint16_t used = record->used;
            if (used != 0) {
                static_cast<void>(WindowItemDrag_Start(*callbackWindow.ownerSession, hovered + 100, 0));
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            }
            consumed = 1;
        }
        if ((platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_RDown) != 0) {
            std::uint16_t used = record->used;
            if (used != 0) {
                std::int32_t page = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20);
                std::int32_t pages = record->pages;
                ++page;
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20 = static_cast<std::uint32_t>(page);
                if (page >= pages) {
                    WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value20 = 0;
                }
            }
            consumed = 1;
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 2) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source >= 100) {
            const WindowInstance* const window = currentWindow;
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t elementX = element.x;
                const std::int32_t windowX = window->x;
                const std::int32_t left = elementX + 50 * ((source - 100) % 5) + windowX + 13;
                const std::int32_t elementY = element.y;
                const std::int32_t windowY = window->y;
                const std::int32_t top = elementY + 52 * ((source - 100) / 5) + windowY + 26;
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(left + 2), static_cast<std::uint16_t>(top + 2),
                    static_cast<std::uint16_t>(left + 46), static_cast<std::uint16_t>(top + 46),
                    223, 254, 0);
            }
        }
    }
    if (hovered >= 0) {
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t elementX = element.x;
            const std::int32_t windowX = window->x;
            const std::int32_t left = elementX + 50 * (hovered % 5) + windowX + 13;
            const std::int32_t elementY = element.y;
            const std::int32_t windowY = window->y;
            const std::int32_t top = elementY + 52 * (hovered / 5) + windowY + 26;
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top),
                static_cast<std::uint16_t>(left + 48), static_cast<std::uint16_t>(top + 48),
                223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
        }
        std::uint16_t used = storage.groups[0].items[hovered].used;
        if (used != 0) {
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C = static_cast<std::uint32_t>(hovered + 100);
        }
    }
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    static_cast<void>(render::DrawText_456780(
        0, 0, 3, 1, 0, L"", 0, 0));
    descriptor.color = color;
    std::wstring buffer;
    for (std::int32_t position = 0; position < 20; ++position) {
        const auto* const record = &storage.groups[0].items[position];
        std::uint16_t used = record->used;
        if (used == 0) {
            continue;
        }
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t elementX = element.x;
            const std::int32_t windowX = window->x;
            const std::int32_t x = elementX + 50 * (position % 5) + windowX + 37;
            const std::int32_t elementY = element.y;
            const std::int32_t windowY = window->y;
            const std::int32_t y = elementY + 52 * (position / 5) + windowY + 51;
            std::int32_t imageNo = record->imageNo;
            static_cast<void>(cg::render::DrawGraphic(x, y, 223, imageNo, 0, &descriptor));
            std::int32_t count = record->count;
            if (count > 0) {
                cg::text::FormatTo(buffer, L"{:3}", count);
                static_cast<void>(render::DrawText_456780(
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x - 3)),
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 7)),
                    3, 1, 1, buffer, 0, 0));
            }
        }
    }
    return consumed;
}

// 原函数：0x004AA9C0。
static std::int32_t WindowBank_ButtonPreviousPet(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    WindowState* const windowState = (&WindowRuntime_States(*callbackWindow.ownerSession)[callbackWindow.id]);
    std::uint32_t* const scroll = elementId >= static_cast<ElementId>(WindowBankElementId::Element26) ? &windowState->value28 : &windowState->value24;
    std::int32_t result = 0;
    if ((state & MouseFlag_LRepeatDown) != 0) {
        const std::int32_t value = std::bit_cast<std::int32_t>(*scroll);
        if (value > 0) {
            *scroll = static_cast<std::uint32_t>(value - 1);
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
        WindowInstance* const window = currentWindow;
        const std::int32_t current = std::bit_cast<std::int32_t>(*scroll);
        auto* const indexedElement = window->FindElementById(NativeElementKey(index - 1));
        if (indexedElement) {
            static_cast<void>(WindowScroll_SetPosition(indexedElement, 2, current));
        }
        result = 1;
    }
    if (graphic) graphic->imageNo = 243090;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243092;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 243091;
    }
    return result;
}

// 原函数：0x004AAA70。
static std::int32_t WindowBank_ButtonNextPet(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    WindowState* const windowState = (&WindowRuntime_States(*callbackWindow.ownerSession)[callbackWindow.id]);
    std::uint32_t* const scroll = elementId >= static_cast<ElementId>(WindowBankElementId::Element26) ? &windowState->value28 : &windowState->value24;
    std::int32_t result = 0;
    if ((state & MouseFlag_LRepeatDown) != 0) {
        const std::int32_t value = std::bit_cast<std::int32_t>(*scroll);
        if (value < 2) {
            *scroll = static_cast<std::uint32_t>(value + 1);
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
        const std::int32_t current = std::bit_cast<std::int32_t>(*scroll);
        WindowInstance* const window = currentWindow;
        auto* const indexedElement = window->FindElementById(NativeElementKey(index - 2));
        if (indexedElement) {
            static_cast<void>(WindowScroll_SetPosition(indexedElement, 2, current));
        }
        result = 1;
    }
    if (graphic) graphic->imageNo = 243093;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243095;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 243094;
    }
    return result;
}

// 原函数：0x004AAB20。
static std::int32_t WindowBank_ScrollPets(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowState* const windowState = (&WindowRuntime_States(*callbackWindow.ownerSession)[callbackWindow.id]);
    std::uint32_t* const scroll = elementId >= static_cast<ElementId>(WindowBankElementId::Element26) ? &windowState->value28 : &windowState->value24;
    if ((state & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        const std::int32_t wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(*callbackWindow.ownerSession));
        const std::int32_t current = std::bit_cast<std::int32_t>(*scroll);
        auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index - 3));
        if (indexedElement) {
            *scroll = static_cast<std::uint32_t>(
                WindowScroll_ApplyWheel(indexedElement, current, 2, wheel));
        }
    }
    return 0;
}

// 原函数：0x004AAEC0。
static std::int32_t WindowBank_HandleOwnPetRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    const std::int32_t scroll = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value24);
    const std::int32_t petIndex = std::bit_cast<std::int16_t>(
        callbackWindow.ownerSession->WorldScene().petPairs[index + scroll - 14].index);
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    // 原4AAEEC/4AB245各执行一次，三次索引查询和费用累计都不能复用前次结果。
    const auto drawDragSource = [elementId, currentWindow, &callbackWindow, &storage]() {
        if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 3) {
            const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
            if (source < 100 && WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 41 && WindowDrag_ReadFocusElement(*callbackWindow.ownerSession) == elementId) {
                const std::int32_t firstPosition = WindowItem_FindSortedPetIndex(*callbackWindow.ownerSession, source);
                const std::int32_t firstScroll = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value24);
                if (firstPosition - firstScroll >= 0) {
                    const std::int32_t secondPosition = WindowItem_FindSortedPetIndex(*callbackWindow.ownerSession, source);
                    const std::int32_t secondScroll =
                        std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value24);
                    if (secondPosition - secondScroll < 3) {
                        const std::int32_t position = WindowItem_FindSortedPetIndex(*callbackWindow.ownerSession, source);
                        const std::int32_t currentScroll =
                            std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value24);
                        const std::int32_t elementIndex = 14 - currentScroll + position;
                        const WindowInstance* const window = currentWindow;
                        const std::int32_t y = window->y;
                        const std::int32_t x = window->x;
                        auto* const elementPtr = window->FindElementById(NativeElementKey(elementIndex));
                        if (elementPtr) {
                            const WindowElement& element = (*elementPtr);
                            cg::render::DrawGraphicHover(
                                static_cast<std::uint16_t>(x + element.x + 2),
                                static_cast<std::uint16_t>(y + element.y + 2),
                                static_cast<std::uint16_t>(x + element.width + element.x - 2),
                                static_cast<std::uint16_t>(y + element.height + element.y - 2),
                                223, 254, 0);
                        }
                    }
                }
                const std::int32_t level = callbackWindow.ownerSession->WorldScene().player->level;
                storage.value += level;
            }
        }
    };
    drawDragSource();
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 3) {
        consumed = 1;
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source != petIndex) {
            bool allowed = true;
            if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10 == 1 && petIndex < 5 && source >= 100) {
                const auto& pet = (*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex];
                const std::int32_t itemSlots = pet.values6D8[0];
                bool empty = true;
                for (std::int32_t slot = 0; slot < itemSlots; ++slot) {
                    if (pet.items6E4[slot].used != 0) {
                        empty = false;
                        break;
                    }
                }
                allowed = pet.values6D8[1] <= 0 && empty;
            }
            if (allowed) {
                WindowItem_RequestPetTransfer(*callbackWindow.ownerSession, 41, index, source, petIndex);
            } else {
                world::AppendChatMessage_44B050(*callbackWindow.ownerSession, L"宠物欲放入家族宠物库，请卸下宠物身上的装备后再操作。" /* 原常量参考：0x00587900。 */, 4, 3);
            }
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    const bool hover = (events & MouseFlag_Hover) != 0;
    if (hover && (*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex].used != 0) {
        const std::int32_t level = callbackWindow.ownerSession->WorldScene().player->level;
        const std::int32_t amount = callbackWindow.ownerSession->WorldScene().player->valueFC;
        if (amount >= level) {
            uiFrame.hoverText = L"用滑鼠拖放来存放宠物。";
        }
    }
    const auto& pet = (*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex];
    const std::uint16_t used = pet.used;
    if (used != 0 && (events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0
        && (platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_LDblClick) != 0) {
        if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 41 || WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 0) {
            static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            std::int32_t target = 0;
            for (; target < 5; ++target) {
                std::uint16_t targetUsed = storage.pets[target].used;
                if (targetUsed == 0) {
                    break;
                }
            }
            if (target < 5) {
                bool allowed = true;
                if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10 == 1 && petIndex < 5) {
                    const std::int32_t itemSlots = pet.values6D8[0];
                    bool empty = true;
                    for (std::int32_t slot = 0; slot < itemSlots; ++slot) {
                        if (pet.items6E4[slot].used != 0) {
                            empty = false;
                            break;
                        }
                    }
                    allowed = pet.values6D8[1] <= 0 && empty;
                }
                if (allowed) {
                    WindowItem_RequestPetTransfer(*callbackWindow.ownerSession, 41, index, petIndex, target + 100);
                } else {
                    world::AppendChatMessage_44B050(*callbackWindow.ownerSession, L"宠物欲放入家族宠物库，请卸下宠物身上的装备后再操作。" /* 原常量参考：0x00587900。 */, 4, 3);
                }
            }
        }
        consumed = 1;
    } else if (hover && (events & MouseFlag_LDownEvent) != 0) {
        if (used != 0) {
            static_cast<void>(WindowPetDrag_Start(*callbackWindow.ownerSession, petIndex, 1));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        }
        consumed = 1;
    }
    drawDragSource();
    if (hover) {
        const std::uint32_t imageNo = callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex;
        auto* const indexedElement = currentWindow->FindElementById(elementId);
        if (indexedElement) {
            WindowElement_DrawHoverFrame(indexedElement, 1, imageNo);
        }
        if (pet.used != 0) {
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C = static_cast<std::uint32_t>(petIndex + 200);
        }
    }
    if ((events & MouseFlag_Dragging) != 0) {
        const std::uint32_t imageNo = callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex;
        auto* const indexedElement = currentWindow->FindElementById(elementId);
        if (indexedElement) {
            WindowElement_DrawHoverFrame(indexedElement, 1, imageNo);
        }
        if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 3 && WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) >= 100) {
            const std::int32_t level = callbackWindow.ownerSession->WorldScene().player->level;
            storage.value += level;
        }
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement& element = (*elementPtr);
        const std::int16_t y = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(element.y + window->y));
        const std::int16_t x = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(element.x + window->x));
        WindowBank_DrawOwnPetTooltip(*callbackWindow.ownerSession, x, y, petIndex, 3);
    }
    return consumed;
}

// 原函数：0x004AB710。
static std::int32_t WindowBank_HandleStoredPetRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    const std::int32_t scroll = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value28);
    const std::int32_t petIndex = scroll + index - 17;
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    std::wstring buffer;
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 3) {
        consumed = 1;
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source != petIndex + 100) {
            bool allowed = true;
            if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10 == 1 && source < 5) {
                const auto& sourcePet = (*callbackWindow.ownerSession->WorldScene().petRecords)[source];
                const std::int32_t weight = sourcePet.values6D8[1];
                const std::int32_t itemSlots = sourcePet.values6D8[0];
                const bool hasWeight = weight > 0;
                // 此路径仅在重量与有效装备同时存在时拒绝，原循环固定六槽。
                for (std::int32_t slot = 0; slot < 6; ++slot) {
                    if (slot < itemSlots && sourcePet.items6E4[slot].used != 0) {
                        allowed = !hasWeight;
                        break;
                    }
                }
            }
            if (allowed) {
                WindowItem_RequestPetTransfer(*callbackWindow.ownerSession, 41, index, source, petIndex + 100);
            } else {
                world::AppendChatMessage_44B050(*callbackWindow.ownerSession, L"宠物欲放入家族宠物库，请卸下宠物身上的装备后再操作。" /* 原常量参考：0x00587900。 */, 4, 3);
            }
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    const bool hover = (events & MouseFlag_Hover) != 0;
    if (hover) {
        std::uint16_t used = storage.pets[petIndex].used;
        if (used != 0) {
            uiFrame.hoverText = L"用滑鼠拖放来提领宠物。";
        }
    }
    const auto* const record = &storage.pets[petIndex];
    std::uint16_t used = record->used;
    if (used != 0 && (events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0
        && (platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_LDblClick) != 0) {
        if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 41 || WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 0) {
            static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            std::int32_t position = 0;
            for (; position < 5; ++position) {
                const std::int32_t target = std::bit_cast<std::int16_t>(
                    callbackWindow.ownerSession->WorldScene().petPairs[position].index);
                if ((*callbackWindow.ownerSession->WorldScene().petRecords)[target].used == 0) {
                    break;
                }
            }
            if (position < 5) {
                const std::int32_t target = std::bit_cast<std::int16_t>(
                    callbackWindow.ownerSession->WorldScene().petPairs[position].index);
                cg::text::FormatTo(buffer, L"P|{}|{}", petIndex + 100, target);
                const std::wstring escapedReply = input::EscapeTextAndNotify(buffer, 255);
                const std::int32_t userState =
                    std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].userState.value);
                const std::int32_t value14 = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value14);
                const std::int32_t y =
                    static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
                const std::int32_t x =
                    static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
                static_cast<void>(callbackWindow.ownerSession->Connection().SendDialogResponse(x, y, value14, userState, 0, escapedReply));
            }
        }
        consumed = 1;
    } else if (hover && (events & MouseFlag_LDownEvent) != 0) {
        if (used != 0) {
            static_cast<void>(WindowPetDrag_Start(*callbackWindow.ownerSession, petIndex + 100, 1));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        }
        consumed = 1;
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 3) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source < 100) {
            WindowInstance* const window = currentWindow;
            const std::int32_t level = callbackWindow.ownerSession->WorldScene().player->level;
            auto* const element14 = window->FindElementById(WindowBankElementId::Element14);
            if (element14) {
                auto* const text = element14->data.text;
                cg::text::FormatTo(text->text, L"{:10}", level);
            }
        } else {
            const std::int32_t slot = source - 100;
            if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 41 && WindowDrag_ReadFocusElement(*callbackWindow.ownerSession) == elementId) {
                const std::int32_t currentScroll =
                    std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value28);
                const std::int32_t row = slot - currentScroll;
                if (row >= 0 && row < 3) {
                    const WindowInstance* const window = currentWindow;
                    const std::int32_t y = window->y;
                    const std::int32_t x = window->x;
                    auto* const elementPtr = window->FindElementById(NativeElementKey(row + 17));
                    if (elementPtr) {
                        const WindowElement& element = (*elementPtr);
                        cg::render::DrawGraphicHover(
                            static_cast<std::uint16_t>(x + element.x + 2),
                            static_cast<std::uint16_t>(y + element.y + 2),
                            static_cast<std::uint16_t>(x + element.width + element.x - 2),
                            static_cast<std::uint16_t>(y + element.height + element.y - 2),
                            223, 254, 0);
                    }
                }
            }
        }
    }
    if (hover) {
        used = record->used;
        if (used != 0) {
            const std::uint32_t imageNo = callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex;
            auto* const indexedElement = currentWindow->FindElementById(elementId);
            if (indexedElement) {
                WindowElement_DrawHoverFrame(indexedElement, 1, imageNo);
            }
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].actionFlags1C = static_cast<std::uint32_t>(petIndex + 300);
        }
    }
    if ((events & MouseFlag_Dragging) != 0) {
        const std::uint32_t imageNo = callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex;
        auto* const indexedElement = currentWindow->FindElementById(elementId);
        if (indexedElement) {
            WindowElement_DrawHoverFrame(indexedElement, 1, imageNo);
        }
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement& element = (*elementPtr);
        const std::int16_t y = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(element.y + window->y));
        const std::int16_t x = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(element.x + window->x));
        WindowBank_DrawStoredPetTooltip(*callbackWindow.ownerSession, x, y, petIndex, 3);
    }
    return consumed;
}

// SDM01：原4ABB20完整233条；存/取原上限、AL钳回、转义后字段/Y-X与发送后fresh金额发布保，真实返回0。
// 原函数：0x004ABB20。
static std::int32_t WindowBank_HandleAmount(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    // 原未识别kind/side或非30/31元素走未初始化局部路径，不补默认值。
    std::int32_t maximum = 0;
    std::uint8_t result = 0;
    if (elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount)) {
        const std::uint32_t kind = WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value10;
        if (kind == 0 || kind == 1) {
            const auto side = business.valueD67618;
            if (side == 0 || side == 1) {
                if (kind == 0) {
                    const std::int32_t limit = callbackWindow.ownerSession->WorldScene().player->values15BD0[side + 1];
                    maximum = limit - storage.groups[side].amount;
                } else {
                    maximum = 1000000 - storage.groups[side].amount;
                }
            }
        }
        const std::int32_t amount = callbackWindow.ownerSession->WorldScene().player->valueFC;
        if (maximum > amount) {
            maximum = amount;
        }
        const std::uint8_t keyboard =
            callbackWindow.ownerSession->UiFrame().inputState.currentContext == &inputs.storageAmount ? 2 : 0;
        result = WindowInput_HandleNumber(currentWindow, 30, state, maximum, 223,
            gStorageDepositHints57EDD4.data(), keyboard, 0xFFFFFFFFu);
    } else if (elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount_32)) {
        const std::int32_t limit = callbackWindow.ownerSession->WorldScene().player->values15BD0[static_cast<std::int32_t>(0)];
        maximum = limit - callbackWindow.ownerSession->WorldScene().player->valueFC;
        const std::int32_t side = std::bit_cast<std::int32_t>(business.valueD67618);
        std::int32_t amount = storage.groups[side].amount;
        if (maximum > amount) {
            maximum = amount;
        }
        const std::uint8_t keyboard =
            callbackWindow.ownerSession->UiFrame().inputState.currentContext == &inputs.storageAmount ? 2 : 0;
        result = WindowInput_HandleNumber(currentWindow, 31, state, maximum, 223,
            gStorageWithdrawHints57EDEC.data(), keyboard, 0xFFFFFFFFu);
    }
    WindowInstance* window;
    if ((result & 1u) != 0) {
        window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            WindowElement* const element = elementPtr;
            if (std::bit_cast<std::int32_t>(element->state) > maximum) {
                element->state = static_cast<std::uint32_t>(maximum);
                window = currentWindow;
            }
        }
    } else {
        window = currentWindow;
    }
    if ((result & 2u) != 0) {
        if (elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount) || elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount_32)) {
            std::wstring buffer;
            auto* const valueElement = window->FindElementById(elementId);
            if (valueElement) {
                const std::int32_t value = std::bit_cast<std::int32_t>(valueElement->state);
                cg::text::FormatTo(buffer, elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount) ? L"G|{}" : L"D|{}", value);
            }
            const std::wstring escapedReply = input::EscapeTextAndNotify(buffer, 255);
            const std::int32_t userState =
                std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].userState.value);
            const std::int32_t value14 = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Bank].value14);
            const std::int32_t y =
                static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
            const std::int32_t x =
                static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
            static_cast<void>(callbackWindow.ownerSession->Connection().SendDialogResponse(x, y, value14, userState, 0, escapedReply));
            window = currentWindow;
            auto* const confirmedElement = window->FindElementById(elementId);
            if (confirmedElement) {
                const std::int32_t confirmed = std::bit_cast<std::int32_t>(confirmedElement->state);
                const std::int32_t side = std::bit_cast<std::int32_t>(business.valueD67618);
                storage.lastAmounts[side] = confirmed;
            }
        }
        if (auto* const indexedElement = window->FindElementById(elementId); indexedElement) indexedElement->state = 0;
        window = currentWindow;
    }
    if (elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount)) {
        auto* const handleAmountElement = window->FindElementById(WindowBankElementId::HandleAmount);
        if (handleAmountElement) {
            cg::text::FormatTo(storage.amountTexts[0], L"{:9}", std::bit_cast<std::int32_t>(handleAmountElement->state));
        }
        const std::int32_t side = std::bit_cast<std::int32_t>(business.valueD67618);
        cg::text::FormatTo(storage.amountTexts[1], L"{:9}", storage.lastAmounts[side]);
    } else if (elementId == static_cast<ElementId>(WindowBankElementId::HandleAmount_32)) {
        auto* const handleAmount_32Element = window->FindElementById(WindowBankElementId::HandleAmount_32);
        if (handleAmount_32Element) {
            cg::text::FormatTo(storage.amountTexts[1], L"{:9}", std::bit_cast<std::int32_t>(handleAmount_32Element->state));
        }
        const std::int32_t side = std::bit_cast<std::int32_t>(business.valueD67618);
        cg::text::FormatTo(storage.amountTexts[0], L"{:9}", storage.lastAmounts[side]);
    }
    return 0;
}

// 原函数：0x004A9B00。
static std::int32_t WindowBank_DrawCounts(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& storage = callbackWindow.ownerSession->UiFrame().native.storage;
    std::wstring buffer;
    std::int32_t count = 0;
    for (std::int32_t index = 8; index < 28; ++index) {
        if (callbackWindow.ownerSession->WorldScene().playerItems[index].used != 0) {
            ++count;
        }
    }
    cg::text::FormatTo(buffer, L"{:3}", count);
    WindowInstance* window = currentWindow;
    std::int32_t y = window->y + 285;
    std::int32_t x = window->x + 357;
    WindowNumber_Draw(x, y, buffer, 3, 0, 1, 223);
    count = 0;
    for (std::int32_t index = 0; index < 5; ++index) {
        if ((*callbackWindow.ownerSession->WorldScene().petRecords)[index].used != 0) {
            ++count;
        }
    }
    cg::text::FormatTo(buffer, L"{:3}", count);
    window = currentWindow;
    y = window->y + 285;
    x = window->x + 442;
    WindowNumber_Draw(x, y, buffer, 3, 0, 1, 223);
    cg::text::FormatTo(buffer, L"{:10}", callbackWindow.ownerSession->WorldScene().player->valueFC);
    window = currentWindow;
    y = window->y + 285;
    x = window->x + 527;
    WindowNumber_Draw(x, y, buffer, 3, 0, 1, 223);
    count = 0;
    for (std::int32_t index = 0; index < 20; ++index) {
        if (storage.groups[0].items[index].used != 0) {
            ++count;
        }
    }
    cg::text::FormatTo(buffer, L"{:3}", count);
    window = currentWindow;
    y = window->y + 285;
    x = window->x + 85;
    WindowNumber_Draw(x, y, buffer, 3, 0, 1, 223);
    count = 0;
    for (std::int32_t index = 0; index < 5; ++index) {
        if (storage.pets[index].used != 0) {
            ++count;
        }
    }
    cg::text::FormatTo(buffer, L"{:3}", count);
    window = currentWindow;
    y = window->y + 285;
    x = window->x + 170;
    WindowNumber_Draw(x, y, buffer, 3, 0, 1, 223);
    cg::text::FormatTo(buffer, L"{:10}", storage.groups[business.valueD67618].amount);
    window = currentWindow;
    y = window->y + 285;
    x = window->x + 255;
    WindowNumber_Draw(x, y, buffer, 3, 0, 1, 223);
    return 0;
}

// 原函数：0x004AC200。
std::int32_t WindowBank_ButtonCloseIcon(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        if ((state & MouseFlag_Hover) != 0) {
            uiFrame.hoverText = L"关闭这个视窗。";
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            window->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
        }
        graphic->imageNo = 243000;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 243002;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            graphic->imageNo = 243001;
        }
    }
    return 0;
}

// 原函数：0x004A9350。
std::int32_t WindowBank_ButtonClose(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        if ((state & MouseFlag_Hover) != 0) {
            uiFrame.hoverText = L"关闭此视窗";
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            window->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
        }
        graphic->imageNo = 243048;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 243050;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            graphic->imageNo = 243049;
        }
    }
    return 0;
}

// 银行宠物记录：25个基本字段 + 技能名 + 装备名。服务端版本不同字段数不同：
// 新格式 20技能+6装备（51字段）；cg.exe 原版 0x49CFF6 为 10技能、无装备（35字段，金币在第297段）。
struct WindowBankPetLayout {
    std::int32_t fields;
    std::int32_t techniques;
    std::int32_t equipment;
};
constexpr std::array<WindowBankPetLayout, 3> kWindowBankPetLayouts {{
    {25 + 20 + 6, 20, 6},
    {25 + 10 + 6, 10, 6},
    {25 + 10, 10, 0},
}};

// 按与 ExtractDelimitedField 相同的 GBK 规则计段（尾字节可能是'|'），末尾空段不计。
static std::int32_t WindowBank_CountFields(const char* const text)
{
    std::int32_t count = 1;
    const char* last = text;
    for (const char* next = network::FindNextDelimitedField_52CEA0(text, '|'); next != nullptr;
         next = network::FindNextDelimitedField_52CEA0(next, '|')) {
        ++count;
        last = next;
    }
    if (count > 1 && *last == '\0') {
        --count;
    }
    return count;
}

// A包：20物品(2..121) + 5宠物 + 金币（最后一段）。按总段数反推宠物字段数。
static WindowBankPetLayout WindowBank_DetectFullLayout(const std::int32_t fieldCount)
{
    for (const auto& layout : kWindowBankPetLayouts) {
        if (fieldCount == 122 + 5 * layout.fields) {
            return layout;
        }
    }
    for (const auto& layout : kWindowBankPetLayouts) {
        if (fieldCount >= 122 + 5 * layout.fields) {
            return layout;
        }
    }
    return kWindowBankPetLayouts.back();
}

// P包：若干组 [序号 + 宠物字段]，至多5组，各格式的组长倍数在5组内互不相同。
static WindowBankPetLayout WindowBank_DetectPetUpdateLayout(const std::int32_t fieldCount)
{
    const std::int32_t recordFields = fieldCount - 1;
    for (const auto& layout : kWindowBankPetLayouts) {
        if (recordFields > 0 && recordFields % (1 + layout.fields) == 0) {
            return layout;
        }
    }
    return kWindowBankPetLayouts.front();
}

// SGM01：原4A84A0完整1002条；A/G/I/P及记录失败续行、金额解析后fresh组写入保，仅A返回S32 1。
// 原函数：0x004A84A0。
std::int32_t WindowBank_ReceiveStorageData(session::ClientSession& session, const char* const text)
{
    auto& storage = session.UiFrame().native.storage;
    auto& business = session.UiFrame().native.business;
    char buffer[3072];
    if (network::ExtractDelimitedField_52CED0(text, '|', 1, 1023, buffer) != 0) {
        return 0;
    }
    input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
    if (std::strlen(buffer) != 1) {
        return 0;
    }
    const auto readItem = [&](WindowStorageItem* const record, const std::int32_t index,
                              const std::int32_t field, const bool requireDescriptionField) {
        const std::int32_t imageNo = network::ParseDelimitedInteger_52CFA0(text, '|', field);
        if (imageNo <= 0) {
            return;
        }
        record->used = std::uint16_t{1};
        record->imageNo = imageNo;
        record->count = network::ParseDelimitedInteger_52CFA0(text, '|', field + 1);
        record->flags = network::ParseDelimitedInteger_52CFA0(text, '|', field + 2);
        if (network::ExtractDelimitedField_52CED0(text, '|', field + 3, 1023, buffer) != 0) {
            return;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
        record->name = cg::text::FromGbkWide(std::strlen(buffer) > 28 ? "???" : buffer);
        if (network::ExtractDelimitedField_52CED0(text, '|', field + 4, 1023, buffer) != 0) {
            return;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
        if (std::strlen(buffer) != 0) {
            record->memo = cg::text::FromGbkWide(buffer);
        }
        const std::int32_t descriptionStatus =
            network::ExtractDelimitedField_52CED0(text, '|', field + 5, 1023, buffer);
        if (requireDescriptionField && descriptionStatus != 0) {
            return;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
        WindowItem_BuildStorageDescription(session, index, 0, buffer);
    };
    const auto readPet = [&](WindowStoragePet* const record, const std::int32_t field,
                             const WindowBankPetLayout& layout) {
        if (network::ExtractDelimitedField_52CED0(text, '|', field, 1023, buffer) != 0) {
            return;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
        record->name = cg::text::FromGbkWide(std::strlen(buffer) > 16 ? "???" : buffer);
        const std::int32_t level = network::ParseDelimitedInteger_52CFA0(text, '|', field + 1);
        record->level = level;
        if (level < 0) {
            return;
        }
        record->used = std::uint16_t{1};
        record->tribe = static_cast<std::uint16_t>(
            network::ParseDelimitedInteger_52CFA0(text, '|', field + 2));
        const std::array<std::int32_t*, 9> firstFields {
            &record->maxHp, &record->maxFp, &record->combatStats[0], &record->combatStats[1], &record->combatStats[2], &record->combatStats[3], &record->combatStats[4], &record->combatValue44, &record->value58,
        };
        for (std::int32_t value = 0; value < 9; ++value) {
            *firstFields[value] = network::ParseDelimitedInteger_52CFA0(text, '|', field + 3 + value);
        }
        network::ExtractDelimitedField_52CED0(text, '|', field + 12, 1023, buffer);
        input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
        record->speciesName = cg::text::FromGbkWide(buffer);
        const std::array<std::int32_t*, 12> lastFields {
            &record->imageNo, &record->baseStats[0], &record->baseStats[1], &record->baseStats[2], &record->baseStats[3], &record->baseStats[4], &record->elements[0], &record->elements[1], &record->elements[2], &record->elements[3], &record->weight, &record->maxWeight,
        };
        for (std::int32_t value = 0; value < 12; ++value) {
            *lastFields[value] = network::ParseDelimitedInteger_52CFA0(text, '|', field + 13 + value);
        }
        const std::int32_t techniques = std::min(layout.techniques, world::kPetTechniqueSlotCount);
        for (std::int32_t skill = 0; skill < techniques; ++skill) {
            network::ExtractDelimitedField_52CED0(text, '|', field + 25 + skill, 1023, buffer);
            input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
            record->techniques[skill].name = cg::text::FromGbkWide(std::strlen(buffer) > 24 ? "???" : buffer);
        }
        const std::size_t equipment = std::min(static_cast<std::size_t>(layout.equipment), record->equipmentNames.size());
        for (std::size_t slot = 0; slot < equipment; ++slot) {
            network::ExtractDelimitedField_52CED0(text, '|',
                field + 25 + layout.techniques + static_cast<std::int32_t>(slot), 1023, buffer);
            input::UnescapeLegacyTextAndNotify_52D2F0(buffer);
            record->equipmentNames[slot] = cg::text::FromGbkWide(std::strlen(buffer) > 28 ? "???" : buffer);
        }
    };
    switch (buffer[0]) {
    case 'A': {
        const WindowBankPetLayout layout = WindowBank_DetectFullLayout(WindowBank_CountFields(text));
        storage.groups[0].items.fill({});
        for (std::int32_t index = 0; index < 20; ++index) {
            readItem(&storage.groups[0].items[index], index, 2 + index * 6, true);
        }
        storage.pets.fill({});
        for (std::int32_t index = 0; index < 5; ++index) {
            readPet(&storage.pets[index], 122 + index * layout.fields, layout);
        }
        const std::int32_t amount = network::ParseDelimitedInteger_52CFA0(text, '|', 122 + 5 * layout.fields);
        const std::int32_t side = std::bit_cast<std::int32_t>(business.valueD67618);
        storage.groups[side].amount = amount;
        return 1;
    }
    case 'G': {
        const std::int32_t amount = network::ParseDelimitedInteger_52CFA0(text, '|', 2);
        const std::int32_t side = std::bit_cast<std::int32_t>(business.valueD67618);
        storage.groups[side].amount = amount;
        return 0;
    }
    case 'I': {
        std::int32_t field = 2;
        std::int32_t index = network::ParseDelimitedInteger_52CFA0(text, '|', field);
        while (index >= 0) {
            if (index < static_cast<std::int32_t>(storage.groups[0].items.size())) {
                auto* const record = &storage.groups[0].items[index];
                *record = {};
                readItem(record, index, field + 1, false);
            }
            field += 7;
            index = network::ParseDelimitedInteger_52CFA0(text, '|', field);
        }
        return 0;
    }
    case 'P': {
        const WindowBankPetLayout layout = WindowBank_DetectPetUpdateLayout(WindowBank_CountFields(text));
        std::int32_t field = 2;
        std::int32_t index = network::ParseDelimitedInteger_52CFA0(text, '|', field);
        while (index >= 0) {
            if (index < static_cast<std::int32_t>(storage.pets.size())) {
                auto* const record = &storage.pets[index];
                *record = {};
                readPet(record, field + 1, layout);
            }
            field += 1 + layout.fields;
            index = network::ParseDelimitedInteger_52CFA0(text, '|', field);
        }
        return 0;
    }
    default:
        return 0;
    }
}

} // namespace detail

} // namespace cg::ui
