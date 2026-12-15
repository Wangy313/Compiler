int main() {
    int a = getint();
    int sum = 0;

    if (a > 0) {
        while (a > 0) {
            sum = sum + a;
            a = a - 1;
        }
    } else {
        sum = -1;
    }

    return sum;
}