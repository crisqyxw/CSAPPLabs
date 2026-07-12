#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
using namespace std;

void bomb() { cout << "BOMB\n"; }
void read_6_nums(array<int, 6> &inp) {
    for (int i = 0; i < 6; i++) {
        cin >> inp[i];
    }
}

array<uintptr_t, 6> addr_table; // 模拟$rsp ~ $rsp+47 的区域，能放6个8位数据
struct node {
    int data;
    int index;
    node *next;
};

int main() {
    array<node, 6> nodes = {{
        {
            960,
            1,
            nullptr,
        },
        {
            54,
            2,
            nullptr,
        },
        {
            456,
            3,
            nullptr,
        },
        {
            906,
            4,
        },
        {
            562,
            5,
            nullptr,
        },
        {
            822,
            6,
            nullptr,
        },
    }};

    for (int i = 0; i < 5; i++) {
        nodes[i].next = &nodes[i + 1];
    }

    // 建好了 arr 表

    array<int, 6> input;
    read_6_nums(input);
    int r13 = 0; // 取地址
    int r12d = 1;
    // 每个数都小于4，且每个数不相等
    while (r12d != 6) {

        // rbp本来应该是直接指向input[current]的指针，存储的是地址，这里直接简化成存值
        auto rbp = input[r13];
        int eax = input[r13]; // 这里直接存的就是值
        if (eax <= 6 && eax >= 1) {
            int ebx = r12d;
            // input[1] ~
            // input[5]中没有任何一个可以和input[0]相同，否则就炸掉
            // 哦也就是说六个都不能相同，看懂了
            while (ebx < 5) {
                eax = input[ebx];
                if (rbp != eax) {
                    ebx++;
                } else {
                    bomb();
                }
            }
            r12d++;
        } else {
            bomb();
        }
    }
    // line 134 从这里开始
    int esi = 0;
    while (esi != 6) {
        int ecx = input[esi];
        // 取首节点
        if (ecx <= 1) {
            // jump to 0x4011e4
            auto *edx = nodes.data();
            addr_table[esi] = (uintptr_t)edx;
            esi++;
            // 循环遍历链表
        } else {
            int eax = 1;
            auto *edx = nodes.data();
            while (eax != ecx) {
                edx = edx->next;
                eax++;
            }
            addr_table[esi] = (uintptr_t)edx;
            esi++;
        }
    }

    // line 155 从这里开始
    // 待翻译内容：
    // 0x401210 <+159>:	lea    rax,[rsp+0x8]
    // 0x401215 <+164>:	lea    rsi,[rsp+0x30]
    //
    // 0x40121a <+169>:	mov    rcx,rbx
    // 0x40121d <+172>:	mov    rdx,QWORD PTR [rax]
    // 0x401220 <+175>:	mov    QWORD PTR [rcx+0x8],rdx
    // 0x401224 <+179>:	add    rax,0x8
    // 0x401228 <+183>:	cmp    rax,rsi
    // 0x40122b <+186>:	je     0x401232 <phase_6+193>
    // 0x40122d <+188>:	mov    rcx,rdx
    // 0x401230 <+191>:	jmp    0x40121d <phase_6+172>
    // 0x401232 <+193>:	mov    QWORD PTR [rdx+0x8],0x0
    // 0x40123a <+201>:	mov    ebp,0x5
    // 0x40123f <+206>:	mov    rax,QWORD PTR [rbx+0x8]
    // 0x401243 <+210>:	mov    eax,DWORD PTR [rax]
    // 0x401245 <+212>:	cmp    DWORD PTR [rbx],eax
    // 0x401247 <+214>:	jge    0x40124e <phase_6+221>
    // 0x401249 <+216>:	call   0x401639 <explode_bomb>
    // 0x40124e <+221>:	mov    rbx,QWORD PTR [rbx+0x8]
    // 0x401252 <+225>:	sub    ebp,0x1
    // 0x401255 <+228>:	jne    0x40123f <phase_6+206>
    // int rbx = stack_top;
    auto *head = (node *)addr_table[0];
    // 按次序建表
    for (int i = 1; i < 6; i++) {
        auto rax = addr_table[i];
        head->next = (node *)rax;
        head = head->next;
    }
    // 此时$rdx指向node 6
    // 所以就是说要将新链表的尾节点next设空的意思
    ((node *)addr_table[5])->next = nullptr;

    // 现在得到新链表
    // 最后一段了，再接再厉啊！！
    // 0x40123f <+206>:	mov    rax,QWORD PTR [rbx+0x8]
    // 0x401243 <+210>:	mov    eax,DWORD PTR [rax]
    // 0x401245 <+212>:	cmp    DWORD PTR [rbx],eax
    // 0x401247 <+214>:	jge    0x40124e <phase_6+221>
    // 0x401249 <+216>:	call   0x401639 <explode_bomb>
    // 0x40124e <+221>:	mov    rbx,QWORD PTR [rbx+0x8]
    // 0x401252 <+225>:	sub    ebp,0x1
    // 0x401255 <+228>:	jne    0x40123f <phase_6+206>
    // 动调有：$rbx -> nodes[0]
    auto *rbx = ((node *)addr_table[0]); // 因为是node[0] + 0ffset 8
                                         // 再取低四位，就是next参量的位置
    // 要求每一位的data都大于下一位的data
    for (int t = 0; t < 5; t++) {

        auto *eax = rbx->next; // 因为是node[0] + 0ffset 8
                               // 再取低四位，就是next参量的位置
        if (rbx->data >= eax->data) {
            rbx = rbx->next;
        } else {
            bomb();
        }
    }
}
