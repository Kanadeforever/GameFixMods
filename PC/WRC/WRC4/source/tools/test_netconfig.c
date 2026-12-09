/* 在普通 C 运行环境中验证 ASI 使用的真实 BML 补丁函数。 */
#include <stdio.h>
#include <string.h>
#include "netconfig.h"

/* 样本长度必须完全匹配；不允许截断或读取额外字节。 */
static int read_sample(const char *path,unsigned char *data) {
    FILE *file=fopen(path,"rb");
    int ok;
    if(!file) return 0;
    ok=fread(data,1,NETCONFIG_SIZE,file)==NETCONFIG_SIZE && fgetc(file)==EOF;
    fclose(file);
    return ok;
}

int main(int argc,char **argv) {
    unsigned char data[NETCONFIG_SIZE],reference[NETCONFIG_SIZE],copy[NETCONFIG_SIZE];
    if(argc!=3 || !read_sample(argv[1],data) || !read_sample(argv[2],reference)) return 1;
    memcpy(copy,data,sizeof(data));
    /* 错误长度和非目标内容必须拒绝，而且不得修改传入缓冲区。 */
    if(patch_netconfig(data,NETCONFIG_SIZE-1) || memcmp(data,copy,sizeof(data))) return 2;
    data[100]^=1;
    copy[100]^=1;
    if(patch_netconfig(data,NETCONFIG_SIZE) || memcmp(data,copy,sizeof(data))) return 3;
    data[100]^=1;
    /* 真实补丁结果必须与按 BML 节点独立生成的参考值完全一致。 */
    if(!patch_netconfig(data,NETCONFIG_SIZE) || memcmp(data,reference,sizeof(data))) return 4;
    /* 已修改的 BML 不应再次命中原版指纹。 */
    if(patch_netconfig(data,NETCONFIG_SIZE) || memcmp(data,reference,sizeof(data))) return 5;
    return 0;
}
