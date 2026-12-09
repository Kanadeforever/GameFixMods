/* 普通 C 测试程序：直接执行发行 ASI 内使用的等长 BML 差分函数。 */
#include <stdio.h>
#include <string.h>
#include "../src/introconfig.h"

/* 只接受长度完全匹配的样本，避免截断数据被误认为正常。 */
static int read_sample(const char *path,unsigned char *data) {
    FILE *file=fopen(path,"rb");
    int ok;
    if(!file) return 0;
    ok=fread(data,1,INTRO_SIZE,file)==INTRO_SIZE && fgetc(file)==EOF;
    fclose(file);
    return ok;
}

int main(int argc,char **argv) {
    unsigned char data[INTRO_SIZE],reference[INTRO_SIZE],copy[INTRO_SIZE],scratch[INTRO_SIZE];
    if(argc!=3 || !read_sample(argv[1],data) || !read_sample(argv[2],reference)) return 1;
    memcpy(copy,data,sizeof(data));
    /* 拒绝异常长度、空指针、同一输入和临时缓冲区；验证没有副作用。 */
    if(patch_intro(data,INTRO_SIZE-1,scratch) || patch_intro(data,INTRO_SIZE,0) ||
       patch_intro(data,INTRO_SIZE,data) || memcmp(data,copy,sizeof(data))) return 2;
    /* 同长度但非目标内容必须拒绝，不得写入原缓冲区。 */
    data[100]^=1; copy[100]^=1;
    if(patch_intro(data,INTRO_SIZE,scratch) || memcmp(data,copy,sizeof(data))) return 3;
    data[100]^=1;
    /* 与独立树结构重编码产生的预期数据逐字节比较。 */
    if(!patch_intro(data,INTRO_SIZE,scratch) || memcmp(data,reference,sizeof(data))) return 4;
    /* 已修改的资源不会被重复修改。 */
    if(patch_intro(data,INTRO_SIZE,scratch) || memcmp(data,reference,sizeof(data))) return 5;
    return 0;
}
