int adjust(int x) {
    return x / 8 + x % 7;
}

int main() {
    int n = getint(), a = getint(), b = getint();
    int sum = 0, j = 0;
    while (j < 3) {
        sum = sum + j;
        j = j + 1;
    }
    int i = 0;
    while (i < n) {
        sum = sum + i * 7 + a * b;
        i = i + 1;
    }
    return adjust(sum);
}
