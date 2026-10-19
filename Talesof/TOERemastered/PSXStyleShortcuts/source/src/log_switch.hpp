#pragma once

// 检查 Windows 进程启动命令行是否显式提供一个完整的 --log 参数。
// 游戏原始可执行文件名也属于命令行的一部分；不能使用子串搜索，
// 否则当文件夹名称包含 --log，或传入 --logging 时，会意外写日志。
// 双引号包围的参数可以包含空格；本功能无需修改或解码其他游戏参数。
namespace native_log {

inline bool isSpace(wchar_t c){
    return c==L' '||c==L'\t'||c==L'\r'||c==L'\n';
}

inline bool hasLogSwitch(const wchar_t* cmd){
    if(!cmd)return false;
    for(unsigned int i=0;cmd[i];){
        while(isSpace(cmd[i]))++i;
        if(!cmd[i])break;
        bool quoted=false;
        if(cmd[i]==L'"'){quoted=true;++i;}
        const unsigned int begin=i;
        if(quoted){
            while(cmd[i]&&cmd[i]!=L'"')++i;
        }else{
            while(cmd[i]&&!isSpace(cmd[i]))++i;
        }
        const unsigned int length=i-begin;
        if(quoted&&cmd[i]==L'"')++i;
        // 必须完整匹配五个字符，且后面已经是参数结束位置。
        if((isSpace(cmd[i])||!cmd[i])&&length==5&&
            cmd[begin]==L'-'&&cmd[begin+1]==L'-'&&
            cmd[begin+2]==L'l'&&cmd[begin+3]==L'o'&&cmd[begin+4]==L'g')return true;
        // 遇到参数中途的引号时，整个参数都不能被拆成 --log。
        while(cmd[i]&&!isSpace(cmd[i]))++i;
    }
    return false;
}
}
