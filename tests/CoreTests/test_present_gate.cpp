#include "shijing/present_gate.h"

#include "test_harness.h"

#include <cstdint>
#include <limits>

namespace {

using shijing::DecodeQuality;
using shijing::FileRevision;
using shijing::FileRevisionTracker;
using shijing::PresentGate;
using shijing::Ticket;

void testReferenceSequence(testing::Context& ctx) {
    // 交接书 7.2 的完整序列：A/B/A、清晰成功后预览失败、替换文件、其他视口/目录、close。
    PresentGate g;
    const Ticket a{1, 1, 11, 1};
    const Ticket b{1, 2, 22, 1};
    const Ticket again{1, 3, 11, 1};

    CHECK(ctx, !g.isOpen());
    CHECK(ctx, !g.wanted().has_value());
    CHECK(ctx, !g.hasShown());
    CHECK(ctx, g.shownQuality() == -1);

    g.select(a);
    CHECK(ctx, g.isOpen());
    CHECK(ctx, g.wanted().has_value() && *g.wanted() == a);
    CHECK(ctx, g.shownQuality() == -1);

    g.select(b);
    CHECK(ctx, g.wanted().has_value() && *g.wanted() == b);
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, !g.accept(a, DecodeQuality::Detail));
    CHECK(ctx, g.accept(b, DecodeQuality::Preview));

    g.select(again);
    CHECK(ctx, g.wanted().has_value() && *g.wanted() == again);
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, !g.accept(a, DecodeQuality::Detail));
    CHECK(ctx, !g.accept(b, DecodeQuality::Detail));
    CHECK(ctx, g.accept(again, DecodeQuality::Fit));

    // 提交成功：质量提升到 fit。之后预览（0）不得再上屏，清晰（2）仍可上屏。
    CHECK(ctx, g.commit(again, DecodeQuality::Fit));
    CHECK(ctx, g.shownQuality() == 1);
    CHECK(ctx, g.hasShown());
    CHECK(ctx, !g.accept(again, DecodeQuality::Preview));
    CHECK(ctx, !g.accept(again, DecodeQuality::Fit));
    CHECK(ctx, g.accept(again, DecodeQuality::Detail));
    CHECK(ctx, !g.commit(again, DecodeQuality::Preview));
    CHECK(ctx, g.shownQuality() == 1);

    // 替换文件（revision 变）、其他视口（view 变）、其他目录（folder 变）、其他选择（selection 变）。
    const Ticket replacedFile{1, 3, 12, 1};
    const Ticket otherView{1, 3, 11, 2};
    const Ticket otherFolder{2, 3, 11, 1};
    const Ticket otherSelection{1, 4, 11, 1};
    CHECK(ctx, !g.accept(replacedFile, DecodeQuality::Detail));
    CHECK(ctx, !g.accept(otherView, DecodeQuality::Detail));
    CHECK(ctx, !g.accept(otherFolder, DecodeQuality::Detail));
    CHECK(ctx, !g.accept(otherSelection, DecodeQuality::Detail));
    CHECK(ctx, !g.commit(replacedFile, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == 1);

    CHECK(ctx, g.commit(again, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == 2);
    CHECK(ctx, !g.accept(again, DecodeQuality::Detail));
    CHECK(ctx, !g.accept(again, DecodeQuality::Fit));
    CHECK(ctx, !g.accept(again, DecodeQuality::Preview));

    g.close();
    CHECK(ctx, !g.isOpen());
    CHECK(ctx, !g.wanted().has_value());
    CHECK(ctx, !g.hasShown());
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, !g.accept(again, DecodeQuality::Detail));
    CHECK(ctx, !g.commit(again, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == -1);
}

void testSelectResetsAndAba(testing::Context& ctx) {
    PresentGate g;
    const Ticket a{1, 1, 11, 1};
    const Ticket b{1, 2, 22, 1};

    // A 清晰成功后 B 预览：B 可上屏，A 迟到结果被拒。
    g.select(a);
    CHECK(ctx, g.commit(a, DecodeQuality::Fit));
    CHECK(ctx, g.shownQuality() == 1);
    CHECK(ctx, !g.accept(b, DecodeQuality::Detail));
    g.select(b);
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, g.accept(b, DecodeQuality::Preview));
    CHECK(ctx, !g.accept(a, DecodeQuality::Detail));
    CHECK(ctx, g.commit(b, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == 2);
    CHECK(ctx, !g.accept(a, DecodeQuality::Detail));

    // A→B→A：再次选 A 会重置已显示质量，之前成功过的清晰帧不能直接复用。
    g.select(a);
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, !g.hasShown());
    CHECK(ctx, g.accept(a, DecodeQuality::Preview));
    CHECK(ctx, g.commit(a, DecodeQuality::Preview));
    CHECK(ctx, g.shownQuality() == 0);
    CHECK(ctx, !g.accept(a, DecodeQuality::Preview));
    CHECK(ctx, g.accept(a, DecodeQuality::Fit));
    CHECK(ctx, g.commit(a, DecodeQuality::Fit));
    CHECK(ctx, g.shownQuality() == 1);
    CHECK(ctx, !g.accept(a, DecodeQuality::Preview));

    // close 后重新 select 也必须从 -1 开始。
    g.close();
    CHECK(ctx, !g.hasShown());
    g.select(b);
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, g.accept(b, DecodeQuality::Preview));
    CHECK(ctx, !g.accept(a, DecodeQuality::Preview));
}

void testCommitOnlyOnAccept(testing::Context& ctx) {
    PresentGate g;
    const Ticket a{7, 8, 9, 10};
    const Ticket b{7, 8, 9, 11};

    CHECK(ctx, !g.commit(a, DecodeQuality::Detail)); // 尚未 select
    CHECK(ctx, g.shownQuality() == -1);

    g.select(a);
    CHECK(ctx, !g.commit(b, DecodeQuality::Detail)); // 票据不匹配
    CHECK(ctx, g.shownQuality() == -1);
    CHECK(ctx, !g.accept(b, DecodeQuality::Preview));

    CHECK(ctx, g.commit(a, DecodeQuality::Preview));
    CHECK(ctx, g.shownQuality() == 0);
    CHECK(ctx, !g.commit(a, DecodeQuality::Preview)); // 质量未提高
    CHECK(ctx, !g.commit(b, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == 0);

    CHECK(ctx, g.commit(a, DecodeQuality::Fit));
    CHECK(ctx, g.shownQuality() == 1);
    CHECK(ctx, !g.commit(a, DecodeQuality::Preview)); // 低质量不得回退
    CHECK(ctx, g.shownQuality() == 1);

    CHECK(ctx, g.commit(a, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == 2);
    CHECK(ctx, !g.commit(a, DecodeQuality::Detail));
    CHECK(ctx, g.shownQuality() == 2);
}

FileRevision makeRevision(const wchar_t* identity, const wchar_t* relativePath, std::int64_t modifiedMs,
                          std::int64_t size, std::uint64_t changeGen = 0) {
    FileRevision rev;
    rev.identityKey = identity;
    rev.relativePath = relativePath;
    rev.modifiedMs = modifiedMs;
    rev.size = size;
    rev.changeGen = changeGen;
    return rev;
}

void testTrackerFirstObservation(testing::Context& ctx) {
    const FileRevision base = makeRevision(L"vol:1", L"a.jpg", 1000, 100);

    FileRevisionTracker tracker;
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, tracker.current().changeGen == 0);
    CHECK(ctx, tracker.current().identityKey.empty());
    CHECK(ctx, tracker.current().relativePath.empty());

    const FileRevision first = tracker.update(base);
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, first.changeGen == 0);
    CHECK(ctx, tracker.current().changeGen == 0);
    CHECK(ctx, tracker.current().identityKey == L"vol:1");
    CHECK(ctx, tracker.current().size == 100);

    // 首次观察保留调用方已有的代号，但绝不自行加一。
    const FileRevision seeded = makeRevision(L"vol:1", L"a.jpg", 1000, 100, 7);
    FileRevisionTracker seededTracker;
    const FileRevision firstSeeded = seededTracker.update(seeded);
    CHECK(ctx, !seededTracker.changed());
    CHECK(ctx, firstSeeded.changeGen == 7);
    CHECK(ctx, seededTracker.current().changeGen == 7);
}

void testTrackerSameSizeOverwrite(testing::Context& ctx) {
    const FileRevision base = makeRevision(L"vol:1", L"a.jpg", 1000, 100);
    FileRevisionTracker tracker;
    tracker.update(base);

    // 同尺寸覆盖写：长度不变，修改时间变化，代号必须递增。
    FileRevision overwrite = makeRevision(L"vol:1", L"a.jpg", 2000, 100);
    const FileRevision afterOverwrite = tracker.update(overwrite);
    CHECK(ctx, tracker.changed());
    CHECK(ctx, afterOverwrite.changeGen == 1);
    CHECK(ctx, tracker.current().changeGen == 1);
    CHECK(ctx, tracker.current().modifiedMs == 2000);
    CHECK(ctx, tracker.current().size == 100);

    // 身份变化（同路径同大小同时间但换了文件 ID）也必须递增。
    FileRevision replaced = makeRevision(L"vol:2", L"a.jpg", 2000, 100);
    const FileRevision afterReplace = tracker.update(replaced);
    CHECK(ctx, tracker.changed());
    CHECK(ctx, afterReplace.changeGen == 2);

    // 版本未变：不递增，并保留当前代号，即使调用方传入的 changeGen 不同。
    FileRevision unchanged = makeRevision(L"vol:2", L"a.jpg", 2000, 100, 0);
    const FileRevision afterUnchanged = tracker.update(unchanged);
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, afterUnchanged.changeGen == 2);
    CHECK(ctx, tracker.current().changeGen == 2);

    // 仅重命名（身份、大小、修改时间都不变）不是内容变化。
    FileRevision renamed = makeRevision(L"vol:2", L"b.jpg", 2000, 100, 0);
    const FileRevision afterRename = tracker.update(renamed);
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, afterRename.changeGen == 2);
    CHECK(ctx, tracker.current().relativePath == L"b.jpg");

    // 大小变化。
    FileRevision grown = makeRevision(L"vol:2", L"b.jpg", 2000, 101);
    const FileRevision afterGrow = tracker.update(grown);
    CHECK(ctx, tracker.changed());
    CHECK(ctx, afterGrow.changeGen == 3);

    // 仅修改时间变化。
    FileRevision touched = makeRevision(L"vol:2", L"b.jpg", 3000, 101);
    const FileRevision afterTouch = tracker.update(touched);
    CHECK(ctx, tracker.changed());
    CHECK(ctx, afterTouch.changeGen == 4);
}

void testTrackerWithoutIdentity(testing::Context& ctx) {
    // 身份不可得时，规范相对路径充当身份。
    const FileRevision a = makeRevision(L"", L"dir/a.jpg", 5, 10);
    FileRevisionTracker tracker;
    tracker.update(a);
    CHECK(ctx, !tracker.changed());

    const FileRevision b = makeRevision(L"", L"dir/b.jpg", 5, 10);
    const FileRevision afterB = tracker.update(b);
    CHECK(ctx, tracker.changed());
    CHECK(ctx, afterB.changeGen == 1);

    const FileRevision bAgain = makeRevision(L"", L"dir/b.jpg", 5, 10, 0);
    const FileRevision afterBAgain = tracker.update(bAgain);
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, afterBAgain.changeGen == 1);

    // 一侧有身份、一侧没有：无法确认是同一版本，按变化处理。
    FileRevisionTracker mixed;
    mixed.update(makeRevision(L"vol:9", L"dir/a.jpg", 5, 10));
    const FileRevision noId = makeRevision(L"", L"dir/a.jpg", 5, 10);
    const FileRevision afterMixed = mixed.update(noId);
    CHECK(ctx, mixed.changed());
    CHECK(ctx, afterMixed.changeGen == 1);
}

void testTrackerReset(testing::Context& ctx) {
    const FileRevision base = makeRevision(L"vol:1", L"a.jpg", 1000, 100);
    FileRevisionTracker tracker;
    tracker.update(base);
    tracker.update(makeRevision(L"vol:1", L"a.jpg", 1000, 101));
    CHECK(ctx, tracker.changed());
    CHECK(ctx, tracker.current().changeGen == 1);

    tracker.reset();
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, tracker.current().changeGen == 0);
    CHECK(ctx, tracker.current().identityKey.empty());
    CHECK(ctx, tracker.current().relativePath.empty());
    CHECK(ctx, tracker.current().size == 0);
    CHECK(ctx, tracker.current().modifiedMs == 0);

    // reset 后第一次 update 再次只建立基线。
    const FileRevision seeded = makeRevision(L"vol:3", L"c.jpg", 4000, 200, 42);
    const FileRevision afterReset = tracker.update(seeded);
    CHECK(ctx, !tracker.changed());
    CHECK(ctx, afterReset.changeGen == 42);
    CHECK(ctx, tracker.current().changeGen == 42);
}

} // namespace

void runPresentGateTests(testing::Context& ctx) {
    testReferenceSequence(ctx);
    testSelectResetsAndAba(ctx);
    testCommitOnlyOnAccept(ctx);
    testTrackerFirstObservation(ctx);
    testTrackerSameSizeOverwrite(ctx);
    testTrackerWithoutIdentity(ctx);
    testTrackerReset(ctx);
}
