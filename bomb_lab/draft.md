# phase_3
参数: 
- char *s in rdi;
- int arg_14h in stack + 0x14


这里表明要输入的元素 >= 3:
```
cmp   eax, 2
```
查看一下待比较的sscanf pattern: "%d %c %d"

> 寄存器参数顺序：
> RDI → str (输入字符串)
> RSI → "%d %c %d" (格式字符串)
> RDX → &arg1
> RCX → &arg2
> R8  → &arg3
> R9  → 后续参数...

所以三个参数分别存放在：
"%d %c %d"
  |  |  |
 +c +11 +10 (base = stack + 0x0)

识别到如下结构
```asm
│       │   0x00400f99      mov   eax, 0x4d                            ; 'M' ; 77
│       │   0x00400f9e      cmp   dword [var_10h], 0x19c
│      ┌──< 0x00400fa6      je    0x401094
│      ││   0x00400fac      call  sym.explode_bomb 
```

显然是switch case做出的跳转流

对于 case_0: 第三个参数是0x19c = 412
第二个参数是M
即可

# phase_4
两个参数
args存在栈上，偏移量是0x10:
0x10 - 4 = args[1] <- $rcx
0x10 - 4 = args[1] <- $rdx

```
(-00...)
(rsp+0xc) $rcx -> (-12 ~ -15) -> 写入为第二个参数
(rsp+0x8) $rdx -> (-16 ~ -23) -> 写入为第一个参数
-24
```

注意到第二个参数被执行:
-2 && cmp to 0x2 -> 必须<= -> 第一个参数 <= 4

同时，由于`jbe`是无符号比较，所以 <2的数-2回绕回一个巨大的数，比较也不成立。

于是得出：第二个参数范围是\[2, 4\]

第一个参数则被赋值到$esi, 其次是edi->0x6

then, enter the func4

$ebp 和 $eax 都是第一个参数 -> 也就是16

由于edi是0x6 != 1 -> 不jump，继续 -> call func4() and rdi-- -> 用旧的参数调用func4
```c
// edi是6, esi是sscanf写入的第一个参数
func4(0x6, INPUT);


int func4 (int edi, int esi) {
    int v1 = edi;
    int v2 = esi;
    ebx = edi                             ; arg1
    if (edi  <= 0) {
        return 0;
    }
    if (v1 != 1) {
        return func4(v1-1, v2) + func4(v1-2, v2) + v2;
    }
    else {
        return v2;
    }
}
```

故func4(6, INPUT) = 20*INPUT
```python
from sympy import symbols, simplify

x = symbols('INPUT')

def func4(n, inp):
    if n <= 0:
        return 0
    if n == 1:
        return inp
    return func4(n - 1, inp) + func4(n - 2, inp) + inp

expr = simplify(func4(6, x))
print(expr)
```

因此，有："60 3"

# phase_5

输入一个长度为6的字符串

```cpp
string s;
int ebx = s[0];

int edx;

array<int, 16> array = {
2, 10, 6, 1,
12, 16, 9, 3,
4, 7, 14, 5,
11, 8, 15, 13,
};

if (strlen(s) != 6) {
    bomb();
}
else {
    int sum = 0;
    for (int idx = 0 ; idx < 6; idx++) {
        // 000...01111
        char ecx = s[idx] & 0b1111;
        sum += array[ecx];
    }
    assert(sum == 0x3a = 58);
}
```

写出求解脚本：
```cpp
#include <array>
#include <cstdio>
#include <iostream>
#include <vector>
using namespace std;

vector<int> find_eq(array<int, 16> &arr, int sp, int left, int target) {
    if (left == 1) {
        // 只剩下一个数要找了
        if (sp > 15) {
            return {};
        } else {
            for (int i = sp; i < 16; i++) {
                if (arr[i] == target) {
                    return {i};
                }
            }
            return {};
        }
    } else {
        for (int t = sp; t < 16; t++) {
            vector<int> right = find_eq(arr, t + 1, left - 1, target - arr[t]);
            if (!right.empty()) {
                // 找到了
                right.push_back(t);
                return right;
            }
        }
        return {};
    }
}

int main() {

    array<int, 16> array = {
        2, 10, 6, 1, 12, 16, 9, 3, 4, 7, 14, 5, 11, 8, 15, 13,
    };
    vector<int> result = find_eq(array, 0, 6, 58);
    if (result.empty()) {
        printf("No Result\n");
    } else {
        for (auto &m : result) {
            printf("%c", m + 0x40);
        }
        printf("\n");
    }
}

```

# phase_6

将rsi赋到stack+0x30 = 48位，依次代表输入的六个数字
```gdb
pwndbg> x/6d $rsp+0x30
0x7fffffffd670:	1	2	3	4
0x7fffffffd680:	5	6
```
即：
+0x58\~0x48: 16位闲置
+0x44\~0x47: 6
+0x40\~0x43: 5
...
+0x30\~0x33: 1 <- r13
+0x2f\~0x00: 47位闲置
+0x00: ? <- rsp

且要求：输入的第一个参数 <= 6

# secret_phase
使用telescope神力，重建树：
```
                36
              /    \
             8      50
           /  \    /  \
          6   22  45  107
         / \  / \ / \  /  \
        1  7 20 35 40 47 99 1001
```
