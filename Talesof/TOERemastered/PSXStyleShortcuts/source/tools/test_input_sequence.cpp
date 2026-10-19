// 原生输入事件序列器回归测试：直接包含正式 DLL 使用的序列器头文件。
// 这些测试不需要游戏或 Windows，验证每个游戏输入帧上的事件边沿和真实按钮保护。
#include "../src/input_sequence.hpp"
#include <cassert>
#include <cstdio>

using native_input::Record;
using native_input::Sequencer;

struct FakeInput {
    Record records[native_input::RECORD_COUNT]{};
    Sequencer seq{};
    bool battle = true;

    void event(int id, bool held, bool pressed, bool released) {
        records[id].held = held;
        records[id].pressed = pressed;
        records[id].released = released;
    }
    void next() {
        // Unity 的原始返回值每帧都会刷新。这些值代表未按按钮，保持其他记录不变。
        for (int i=0; i<native_input::RECORD_COUNT; ++i) {
            records[i].held = 0;
            records[i].pressed = 0;
            records[i].released = 0;
        }
    }
    void tick() { seq.step(records,battle); }
};

static void assertKey(const Record& record,int held,int pressed,int released) {
    assert(record.held==held);
    assert(record.pressed==pressed);
    assert(record.released==released);
}

// 检查 LT 只触发一轮 LB+B：面键的按下、松开和 LB 松开必须分属不同帧。
static void checkLT() {
    FakeInput test;
    test.records[25].untouched[0] = 0xAC;
    test.event(native_input::LT,true,true,false);
    test.tick();
    assertKey(test.records[native_input::LB],1,1,0);
    assertKey(test.records[native_input::B],0,0,0);
    assertKey(test.records[native_input::A],0,0,0);

    test.next();test.event(native_input::LT,true,false,false);test.tick();
    assertKey(test.records[native_input::LB],1,0,0);
    assertKey(test.records[native_input::B],1,1,0);

    test.next();test.event(native_input::LT,true,false,false);test.tick();
    assertKey(test.records[native_input::LB],1,0,0);
    assertKey(test.records[native_input::B],0,0,1);

    test.next();test.event(native_input::LT,true,false,false);test.tick();
    assertKey(test.records[native_input::LB],0,0,1);
    assertKey(test.records[native_input::B],0,0,0);
    assert(test.seq.acceptedLT==1 && test.seq.completedLT==1 && test.seq.ltPress==1);
    assert(test.records[25].untouched[0]==0xAC);
    // 持续按住 LT 不会再次启动技能。
    test.next();test.event(native_input::LT,true,false,false);test.tick();
    assert(test.seq.acceptedLT==1);
}

// 检查 RT 使用同一个原生状态机，只是替换为 A 键，避免方向相反。
static void checkRT() {
    FakeInput test;
    test.event(native_input::RT,true,true,false);test.tick();
    assertKey(test.records[native_input::LB],1,1,0);
    test.next();test.tick();
    assertKey(test.records[native_input::A],1,1,0);
    test.next();test.tick();
    assertKey(test.records[native_input::A],0,0,1);
    test.next();test.tick();
    assertKey(test.records[native_input::LB],0,0,1);
    assert(test.seq.acceptedRT==1 && test.seq.completedRT==1);
}

// 任何战斗外扳机事件都不能新增虚拟按下；退出战斗应清理残留保持。
static void checkOutsideBattle() {
    FakeInput test;
    test.battle=false;
    test.event(native_input::LT,true,true,false);test.tick();
    assertKey(test.records[native_input::LB],0,0,0);
    assert(test.seq.outsideBattle==1);
    test.battle=true;test.next();test.event(native_input::RT,true,true,false);test.tick();
    assertKey(test.records[native_input::LB],1,1,0);
    test.battle=false;test.next();test.tick();
    // 离开战斗后唯一追加的是前一帧模拟 LB 的松开边沿，防止输入卡住。
    assertKey(test.records[native_input::LB],0,0,1);
    assert(test.seq.aborted==1);
    test.next();test.tick();
    assertKey(test.records[native_input::LB],0,0,0);
}

// 验证玩家真实按住 LB 时，虚拟序列不覆盖真实按键或强制松开。
static void checkRealLBAndFace() {
    FakeInput test;
    test.event(native_input::LB,true,true,false);
    test.event(native_input::RT,true,true,false);
    test.tick();
    // 原本就已按下的 LB 不得收到第二个按下边沿。
    assertKey(test.records[native_input::LB],1,1,0);
    test.next();test.event(native_input::LB,true,false,false);test.tick();
    assertKey(test.records[native_input::LB],1,0,0);
    assertKey(test.records[native_input::A],1,1,0);
    test.next();test.event(native_input::LB,true,false,false);test.tick();
    assertKey(test.records[native_input::A],0,0,1);
    test.next();test.event(native_input::LB,true,false,false);test.tick();
    // 完成虚拟序列不应强制松开玩家真实按住的 LB。
    assertKey(test.records[native_input::LB],1,0,0);
    assert(test.seq.completedRT==1);
}

// 两个扳机同时发生时顺序处理，两条完整序列不得互相覆盖。
static void checkSerializeTwoTriggers() {
    FakeInput test;
    test.event(native_input::LT,true,true,false);
    test.event(native_input::RT,true,true,false);
    test.tick();
    assert(test.seq.acceptedLT==1);
    for(int i=0;i<3;++i){test.next();test.tick();}
    assert(test.seq.completedLT==1);
    test.next();test.tick();
    assertKey(test.records[native_input::LB],1,1,0);
    for(int i=0;i<3;++i){test.next();test.tick();}
    assert(test.seq.completedRT==1 && test.seq.queueOverflow==0);
}

// 如果面键被实体输入占用则等待；执行中冲突会取消并释放合成 LB。
static void checkWaitAndAbort() {
    FakeInput test;
    test.event(native_input::A,true,true,false);
    test.event(native_input::RT,true,true,false);
    test.tick();
    assert(test.seq.waitingForFaceRelease==1 && test.seq.acceptedRT==0);
    test.next();test.event(native_input::A,true,false,false);test.tick();
    assert(test.seq.acceptedRT==0);
    test.next();test.event(native_input::A,false,false,true);test.tick();
    assert(test.seq.acceptedRT==1);
    test.next();test.event(native_input::A,true,true,false);test.tick();
    assert(test.seq.aborted==1 && test.seq.completedRT==0);
    assertKey(test.records[native_input::LB],0,0,1);
}

// 物理面键长期按住不允许在十几帧后突然释放技能，最多等待三帧。
static void checkWaitingTimeout() {
    FakeInput test;
    for(int i=0;i<5;++i) {
        test.next();
        test.event(native_input::A,true,i==0,false);
        if(i==0)test.event(native_input::RT,true,true,false);
        test.tick();
    }
    assert(test.seq.expiredRequests==1);
    assert(test.seq.acceptedRT==0);
    test.next();test.tick();
    assertKey(test.records[native_input::LB],0,0,0);
}

int main() {
    checkLT();checkRT();checkOutsideBattle();checkRealLBAndFace();
    checkSerializeTwoTriggers();checkWaitAndAbort();checkWaitingTimeout();
    std::puts("[通过] 原生事件四阶段、真实按键保护、退出战斗释放、并发排队和冲突取消");
}
