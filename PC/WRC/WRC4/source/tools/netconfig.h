#ifndef WRC4_NETCONFIG_H
#define WRC4_NETCONFIG_H

/* WRC4 原版 DATA.MIX 以及已提供的相机、物理 MOD 中，联网 BML 的
   解压内容完全一致。固定大小与完整 FNV-1a 指纹用于限定目标资源。 */
#define NETCONFIG_SIZE 3840u
#define NETCONFIG_HASH 0x2d7fab72u

/* 字形串为 UTF-16LE。TRUE 和 FALSE 的含终止符长度经四字节对齐后
   都是 12 字节，因此四个字段的修改不需要改变任何节点长度或偏移。 */
static int patch_netconfig(unsigned char *data,unsigned int size) {
    static const unsigned char true_text[]={ 'T',0,'R',0,'U',0,'E',0,0,0,0,0 };
    static const unsigned char false_text[]={ 'F',0,'A',0,'L',0,'S',0,'E',0,0,0 };
    unsigned int hash=2166136261u,i;
    if(!data || size!=NETCONFIG_SIZE) return 0;
    for(i=0;i<size;++i) hash=(hash^data[i])*16777619u;
    if(hash!=NETCONFIG_HASH) return 0;
    /* 在任何写入前逐个确认四个原值，避免部分修改或处理未知格式。 */
    for(i=0;i<sizeof(true_text);++i)
        if(data[0x2bc+i]!=true_text[i] || data[0x340+i]!=true_text[i]) return 0;
    if(data[0x878]!='5' || data[0x879]!=0 || data[0x87a]!='.' ||
       data[0x87b]!=0 || data[0x87c]!='0' || data[0x87d]!=0 ||
       data[0x978]!='3' || data[0x979]!=0) return 0;
    /* 仅写入目标字符串；其余节点、属性、头部及填充原样保留。 */
    for(i=0;i<sizeof(false_text);++i) {
        data[0x2bc+i]=false_text[i];
        data[0x340+i]=false_text[i];
    }
    data[0x878]='0'; data[0x87c]='1'; data[0x978]='0';
    return 1;
}
#endif
