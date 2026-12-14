int sum13(
    int a, int b, int c, int d,
    int e, int f, int g, int h,
    int i, int j, int k, int l,
    int m) {

    return a + b + c + d + e + f + g
           + h + i + j + k + l + m;
}

int main() {
    return sum13(
        getint(), getint(), getint(),
        getint(), getint(), getint(),
        getint(), getint(), getint(),
        getint(), getint(), getint(),
        getint()
    );
}