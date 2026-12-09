int main() {
  const int x = 1 + 1;// 在编译期算出来，不需要分配 RISC-V 寄存器或运行时内存。
  return x;
}
