# Signed comparisons, wraparound, and an aliased destination.
x.1 = 2147483647
x.1 = add x.1 1
print x.1
x.1 = add x.1 x.1
print x.1
t0 = mul 1073741824 2
print t0
t0 = mul -1 t0
print t0
t1 = eq 1 1
print t1
t1 = eq t0 0
print t1
t1 = gt 2147483647 t0
print t1
t1 = gt t0 2147483647
print t1
t1 = ge t0 -2147483648
print t1
t1 = ge -2147483648 2147483647
print t1
