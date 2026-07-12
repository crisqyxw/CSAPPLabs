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
