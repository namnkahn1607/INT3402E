# int x = 1 + 2 * 3;
t0 = mul 2 3
t1 = add 1 t0
x.1 = t1

# bool flag = x >= 7 == true;
t2 = ge x.1 7
t3 = eq t2 1
flag.2 = t3

# if (flag) { int x = 10; print(x); } else { print(0); }
ifFalse flag.2 goto L0
x.3 = 10
print x.3
goto L1
L0:
print 0
L1:

# for (int i = 0; 2 > i; i = i + 1) { ... }
i.4 = 0
L2:
t4 = gt 2 i.4
ifFalse t4 goto L3
L4:
t5 = add x.1 1
x.1 = t5
t6 = eq x.1 8
ifTrue t6 goto L4
t7 = add i.4 1
i.4 = t7
goto L2
L3:

# print(x);
print x.1
