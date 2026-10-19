#pragma once

// 游戏原生输入事件序列器。
// 输入来自 Unity 已注册给 GameNative 的按钮记录；这里不读取设备、轴或系统输入。
// 每次 step 表示游戏原生 GetInputInfo 更新一次，四个阶段按原样逐帧输出：
// ① LB 按下；② LB 保持、A/B 按下；③ LB 保持、A/B 松开；④ LB 松开。
// 修改仅针对 GameNative 即将消费的 A、B、LB 记录，其余 171 项保持游戏返回值。
// 真实按键状态永远优先：若玩家本来按住某个键，不会为了合成边沿强行松开它。

namespace native_input {
using U8 = unsigned char;
using U32 = unsigned int;

struct Record {
    U8 held;
    U8 pressed;
    U8 released;
    U8 untouched[17];
};
static_assert(sizeof(Record) == 20, "游戏输入记录尺寸必须为 20 字节");

constexpr int RECORD_COUNT = 174;
constexpr int A = 0;
constexpr int B = 3;
constexpr int LB = 12;
constexpr int LT = 13;
constexpr int RT = 15;

// 仅将真实触发器按下事件排队；不会在持续按住 LT/RT 时重复触发。
// 最多容纳四次独立按下，队列满时丢弃新增请求，避免无限延迟。
struct Sequencer {
    enum Stage : U8 { Idle = 0, ModifierDown = 1, FaceDown = 2, FaceUp = 3, ModifierUp = 4 };
    U8 stage = Idle;
    U8 currentFace = 0;
    U8 waiting[4] = {};
    U8 head = 0;
    U8 count = 0;
    U8 waitFrames = 0;
    U8 lastVirtualLB = 0;
    U8 lastVirtualA = 0;
    U8 lastVirtualB = 0;
    U8 lastEffectiveLB = 0;
    U8 lastEffectiveA = 0;
    U8 lastEffectiveB = 0;
    U32 callbacks = 0;
    U32 ltPress = 0;
    U32 rtPress = 0;
    U32 acceptedLT = 0;
    U32 acceptedRT = 0;
    U32 completedLT = 0;
    U32 completedRT = 0;
    U32 aborted = 0;
    U32 queueOverflow = 0;
    U32 waitingForFaceRelease = 0;
    U32 expiredRequests = 0;
    U32 outsideBattle = 0;

    void enqueue(U8 face) {
        if (count == 4) { ++queueOverflow; return; }
        waiting[(head + count) & 3] = face;
        ++count;
    }

    // 当前组合中止后清除排队。必须在本帧执行释放整理，避免留下虚拟 LB 保持态。
    void cancel() {
        if (stage != Idle) ++aborted;
        stage = Idle;
        count = 0;
        head = 0;
        waitFrames = 0;
        currentFace = 0;
    }

    // 在游戏自己的数据上更新一个按钮：
    //   实体按下与模拟保持合并；只有从未按住转为按住才报告新按下，反之才报告松开。
    //   没涉及模拟输入的记录直接保留原样，尊重 Unity 自己生成的边沿。
    static void combine(Record& record, U8 synthetic, U8 previousSynthetic, U8& previousEffective) {
        const U8 actual = record.held != 0;
        const U8 now = actual || synthetic;
        if (synthetic || previousSynthetic) {
            record.held = now;
            record.pressed = now && !previousEffective;
            record.released = !now && previousEffective;
        }
        previousEffective = record.held != 0;
    }

    // 单次调用恰好推进一个输入帧；不使用定时器或系统时钟。
    void step(Record* data, bool inBattle) {
        ++callbacks;
        const U8 realA = data[A].held != 0;
        const U8 realB = data[B].held != 0;
        const U8 realLB = data[LB].held != 0;
        const U8 ltEdge = data[LT].pressed != 0;
        const U8 rtEdge = data[RT].pressed != 0;
        if (ltEdge) ++ltPress;
        if (rtEdge) ++rtPress;

        if (inBattle) {
            if (ltEdge) enqueue(B);  // LT 对应原版 LB+B。
            if (rtEdge) enqueue(A);  // RT 对应原版 LB+A。
        } else {
            if (ltEdge || rtEdge) ++outsideBattle;
            cancel();
        }

        if (inBattle && stage == Idle && count != 0) {
            // 玩家正在使用面键时，暂不开始附加组合，防止发生两个来源的混合边沿。
            if (realA || realB) {
                ++waitingForFaceRelease;
                // 物理 A/B 持续占用超过三个输入帧时，不延后到很久以后才误触技能。
                // 超期请求直接丢弃，让玩家下一次 LT/RT 按下重新开始。
                if (++waitFrames >= 3) {
                    expiredRequests += count;
                    count = 0;
                    head = 0;
                    waitFrames = 0;
                }
            } else {
                waitFrames = 0;
                currentFace = waiting[head];
                head = (head + 1) & 3;
                --count;
                stage = ModifierDown;
                if (currentFace == B) ++acceptedLT;
                else ++acceptedRT;
            }
        }

        U8 virtualLB = 0;
        U8 virtualA = 0;
        U8 virtualB = 0;
        if (inBattle) {
            switch (stage) {
            case ModifierDown:
                // 第 1 帧：只有 LB；面键必须仍处于未按下状态。
                virtualLB = 1;
                stage = FaceDown;
                break;
            case FaceDown:
                // 第 2 帧：保持 LB，再按下 A 或 B，产生真正的第二次按下边沿。
                if ((currentFace == A && realA) || (currentFace == B && realB)) {
                    // 玩家在中途按下面键，不能伪造重复的按下事件，终止该序列。
                    cancel();
                    break;
                }
                virtualLB = 1;
                if (currentFace == A) virtualA = 1;
                else virtualB = 1;
                stage = FaceUp;
                break;
            case FaceUp:
                // 第 3 帧：释放面键，LB 仍保持。
                virtualLB = 1;
                stage = ModifierUp;
                break;
            case ModifierUp:
                // 第 4 帧：释放 LB，完整结束一轮组合。
                if (currentFace == B) ++completedLT;
                else ++completedRT;
                stage = Idle;
                currentFace = 0;
                break;
            default:
                break;
            }
        }

        // 先操作面键，最后更新修饰键。本帧的所有修改会被原生输入归并过程一并消费。
        combine(data[A], virtualA, lastVirtualA, lastEffectiveA);
        combine(data[B], virtualB, lastVirtualB, lastEffectiveB);
        combine(data[LB], virtualLB, lastVirtualLB, lastEffectiveLB);
        lastVirtualA = virtualA;
        lastVirtualB = virtualB;
        lastVirtualLB = virtualLB;
        // 为兼容真实 LB 长按，整个流程不写入、不清除游戏自己的物理 LB 状态。
        (void)realLB;
    }
};
}
