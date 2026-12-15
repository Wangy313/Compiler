int counter = 0;

int next() {
    counter = counter + 1;
    return counter;
}

int sum17(
    int a, int b, int c, int d,
    int e, int f, int g, int h,
    int i, int j, int k, int l,
    int m, int n, int o, int p,
    int q
) {
    return a+b+c+d+e+f+g+h+i+j+k+l+m+n+o+p+q;
}

int main() {
    return sum17(
        next(), next(), next(), next(),
        next(), next(), next(), next(),
        next(), next(), next(), next(),
        next(), next(), next(), next(),
        next()
    );
}