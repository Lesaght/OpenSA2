#pragma once
#include "cpu.h"
// Each generated basic block enters and leaves with the interpreter's exact
// guest register state. All addresses remain offsets into sa2_guest.
struct Hot {
    Cpu &cpu;
    u &f;
    u *r;
    double *st;
    Hot(Cpu &c,u &flags) : cpu(c),f(flags),r(c.state.gpr),st(c.st) {}
    __attribute__((always_inline)) u alu(u x,u y,u w,bool subtract,u carry=0){
        u mask=maskof(w),sign=(mask>>1)+1;
        x&=mask;y&=mask;
        q sum=q(x)+y+carry;
        u z=(subtract ? x-y-carry : u(sum))&mask;
        bool cf=subtract?(x<y||(x==y&&carry)):(sum>mask);
        bool of=((subtract?(x^y):~(x^y))&(x^z)&sign)!=0;
        f=(f&DF)|flags(z,sign)|cf|(of?OF:0)|((x^y^z)&AF);
        return z;
    }
    __attribute__((always_inline)) u logic(u z,u w){
        u mask=maskof(w);
        z&=mask;
        f=(f&DF)|flags(z,(mask>>1)+1);
        return z;
    }
    __attribute__((always_inline)) u shift(u x,u y,u w,u op){
        y&=31;
        if(!y)return x;
        u sign=(maskof(w)>>1)+1;
        bool left=op==OP_SHL||op==OP_SAL;
        u z=left?x<<y:op==OP_SAR?u(sext(x,w)>>y):x>>y;
        logic(z,w);
        f|=left?!!((x<<(y-1))&sign):((x>>(y-1))&1);
        if((x^z)&sign)f|=OF;
        return z;
    }
    __attribute__((always_inline)) void fpPush(double x){
        for(int i=7;i;i--)st[i]=st[i-1];
        st[0]=x;
    }
    __attribute__((always_inline)) void fpPop(){
        for(int i=1;i<8;i++)st[i-1]=st[i];
    }
    __attribute__((always_inline)) void fpCmp(double x,double y){
        auto &sw=cpu.state.x87_sw;
        sw=(sw&~0x4500)|(x<y?0x100:x==y?0x4000:x>y?0:0x4500);
    }
    __attribute__((always_inline)) double roundFP(double v){
        return cpu.state.x87_cw&0x300?v:double(float(v));
    }
};
