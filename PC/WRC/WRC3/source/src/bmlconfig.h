#ifndef WRC3_BMLCONFIG_H
#define WRC3_BMLCONFIG_H

/* 两个状态机资源均以原始 DATA.MIX 中的完整内容指纹识别。
 * 字符串在原有 UTF-16LE 字段内缩短并以 NUL 填充，因此 BML 文件长度、
 * 节点偏移和父节点长度都保持不变，不需要替换游戏分配的缓冲区。
 */
#define WRC3_INTRO_BML_SIZE 9968u
#define WRC3_INTRO_BML_HASH 0xf0ef8e40u
#define WRC3_INTRO_BML_PATCHED_HASH 0x31b4f42fu

#define WRC3_ONLINE_BML_SIZE 30560u
#define WRC3_ONLINE_BML_HASH 0xa27f22b7u
#define WRC3_ONLINE_BML_PATCHED_HASH 0xfe37a777u

static const BmlStringEdit wrc3_intro_edits[] = {
    {0x036cu, 12u, "3000", "1"},
    {0x0638u, 76u, "INIT_PHASE_POST_LEGALS,MilestoneVideo", "INIT_PHASE_POST_LEGALS,PreIntro"},
    {0x0e34u, 64u, "INIT_PHASE_PRE_INTRO,IntroVideo", "INIT_PHASE_PRE_INTRO,Autosave"},
    {0x1268u, 56u, "EXIT_MOVIE,AutosaveWarning", "EXIT_MOVIE,Autosave"},
    {0x1330u, 32u, "AutosaveWarning", "Autosave"},
    {0x1538u, 12u, "7000", "1"}
};

static const BmlStringEdit wrc3_online_edits[] = {
    {0x1300u, 40u, "CheckInviteRequest", "MainMenu"},
    {0x2bc0u, 60u, "PROCEED_MC,CheckInviteRequest", "PROCEED_MC,MainMenu"},
    {0x2c88u, 56u, "BACK_MC,CheckInviteRequest", "BACK_MC,MainMenu"},
    {0x2d4cu, 64u, "DISABLED_MC,CheckInviteRequest", "DISABLED_MC,MainMenu"},
    {0x2e18u, 56u, "EMPTY_MC,CheckInviteRequest", "EMPTY_MC,MainMenu"},
    {0x2ee8u, 40u, "CheckInviteRequest", "MainMenu"}
};

#endif
