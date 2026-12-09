#ifndef WRC4_INTROCONFIG_H
#define WRC4_INTROCONFIG_H

/* 只识别原版 INITPHASE.BML。修改两条启动状态转换及两个提示的计时，
   不删除初始化状态；等长重编码保留完整的节点结构与文件长度。
   差分表以原始文件偏移为坐标，顺序复制未改的片段，不嵌入整个游戏文件。 */
#define INTRO_SIZE 10792u
#define INTRO_HASH 0xcb861acdu
#define INTRO_PATCHED_HASH 0xa2d4f1bbu

typedef struct IntroEdit {
    unsigned int offset, removed, added;
    const unsigned char *replacement;
} IntroEdit;

/* 由规范 BML 编码结果产生的替换片段，包含变更后的长度字段及 UTF-16LE 值。
   各片段不重叠，且所有偏移均相对于未修改的原始资源。 */
static const unsigned char intro_edit_0[]={0x74,0x02,0x00,0x00};
static const unsigned char intro_edit_1[]={0xa0,0x00,0x00,0x00};
static const unsigned char intro_edit_2[]={0x20,0x00,0x00,0x00};
static const unsigned char intro_edit_3[]={0x04,0x00,0x00,0x00,0x31,0x00,0x00,0x00};
static const unsigned char intro_edit_4[]={0x78,0x01,0x00,0x00};
static const unsigned char intro_edit_5[]={0xcc,0x00,0x00,0x00};
static const unsigned char intro_edit_6[]={0x5c,0x00,0x00,0x00};
static const unsigned char intro_edit_7[]={0x40,0x00,0x00,0x00};
static const unsigned char intro_edit_8[]={0x2c,0x00,0x50,0x00,0x72,0x00,0x65,0x00,0x49,0x00,0x6e,0x00,0x74,0x00,0x72,0x00,0x6f,0x00,0x00,0x00};
static const unsigned char intro_edit_9[]={0x50,0x00,0x00,0x00};
static const unsigned char intro_edit_10[]={0x18,0x00,0x00,0x00};
static const unsigned char intro_edit_11[]={0x09,0x00,0x20,0x00,0x20,0x00,0x20,0x00,0x20,0x00,0x20,0x00,0x20,0x00,0x00,0x00};
static const unsigned char intro_edit_12[]={0x7c,0x01,0x00,0x00};
static const unsigned char intro_edit_13[]={0xd8,0x00,0x00,0x00};
static const unsigned char intro_edit_14[]={0x68,0x00,0x00,0x00};
static const unsigned char intro_edit_15[]={0x4c,0x00,0x00,0x00};
static const unsigned char intro_edit_16[]={0x2c,0x00,0x41,0x00,0x75,0x00,0x74,0x00,0x6f,0x00,0x73,0x00,0x61,0x00,0x76,0x00,0x65,0x00,0x57,0x00,0x61,0x00,0x72,0x00,0x6e,0x00,0x69,0x00,0x6e,0x00,0x67,0x00,0x00,0x00,0x00,0x00};
static const unsigned char intro_edit_17[]={0x70,0x03,0x00,0x00};
static const unsigned char intro_edit_18[]={0xa0,0x00,0x00,0x00};
static const unsigned char intro_edit_19[]={0x20,0x00,0x00,0x00};
static const unsigned char intro_edit_20[]={0x04,0x00,0x00,0x00,0x31,0x00,0x00,0x00};

static const IntroEdit intro_edits[]={
    {0x248u,4u,sizeof(intro_edit_0),intro_edit_0},
    {0x2d8u,4u,sizeof(intro_edit_1),intro_edit_1},
    {0x350u,4u,sizeof(intro_edit_2),intro_edit_2},
    {0x368u,16u,sizeof(intro_edit_3),intro_edit_3},
    {0x508u,4u,sizeof(intro_edit_4),intro_edit_4},
    {0x5b4u,4u,sizeof(intro_edit_5),intro_edit_5},
    {0x61cu,4u,sizeof(intro_edit_6),intro_edit_6},
    {0x634u,4u,sizeof(intro_edit_7),intro_edit_7},
    {0x664u,28u,sizeof(intro_edit_8),intro_edit_8},
    {0xa64u,4u,sizeof(intro_edit_9),intro_edit_9},
    {0xa90u,4u,sizeof(intro_edit_10),intro_edit_10},
    {0xa9cu,4u,sizeof(intro_edit_11),intro_edit_11},
    {0x1250u,4u,sizeof(intro_edit_12),intro_edit_12},
    {0x12f4u,4u,sizeof(intro_edit_13),intro_edit_13},
    {0x135cu,4u,sizeof(intro_edit_14),intro_edit_14},
    {0x1374u,4u,sizeof(intro_edit_15),intro_edit_15},
    {0x13a0u,24u,sizeof(intro_edit_16),intro_edit_16},
    {0x1874u,4u,sizeof(intro_edit_17),intro_edit_17},
    {0x19ccu,4u,sizeof(intro_edit_18),intro_edit_18},
    {0x1a44u,4u,sizeof(intro_edit_19),intro_edit_19},
    {0x1a5cu,16u,sizeof(intro_edit_20),intro_edit_20},
};

/* 输入与临时缓冲区必须不同；先检查整个原版内容，再生成完整的新资源。
   任何长度、偏移或最终指纹不符均直接返回，不会留下只修改一半的 BML。 */
static unsigned int intro_hash(const unsigned char *data,unsigned int size) {
    unsigned int i,h=2166136261u;
    for(i=0;i<size;++i) h=(h^data[i])*16777619u;
    return h;
}
static int patch_intro(unsigned char *data,unsigned int size,unsigned char *scratch) {
    unsigned int i,j,read_pos=0,write_pos=0,unchanged;
    if(!data || !scratch || data==scratch || size!=INTRO_SIZE || intro_hash(data,size)!=INTRO_HASH) return 0;
    for(i=0;i<sizeof(intro_edits)/sizeof(intro_edits[0]);++i) {
        const IntroEdit *e=&intro_edits[i];
        /* 未变的区间和替换区间必须同时在输入、输出容量内。 */
        if(e->offset<read_pos || e->offset>size || e->removed>size-e->offset) return 0;
        unchanged=e->offset-read_pos;
        if(unchanged>size-write_pos || e->added>size-write_pos-unchanged) return 0;
        for(j=0;j<unchanged;++j) scratch[write_pos++]=data[read_pos++];
        read_pos+=e->removed;
        for(j=0;j<e->added;++j) scratch[write_pos++]=e->replacement[j];
    }
    /* 复制末尾的未修改内容，并验证整个新 BML 后才覆盖原缓冲区。 */
    if(size-read_pos!=size-write_pos) return 0;
    while(read_pos<size) scratch[write_pos++]=data[read_pos++];
    if(intro_hash(scratch,size)!=INTRO_PATCHED_HASH) return 0;
    for(i=0;i<size;++i) data[i]=scratch[i];
    return 1;
}
#endif
