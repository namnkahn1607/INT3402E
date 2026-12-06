a.1 = 11
b.2 = 22
c.3 = 33
d.4 = 44
t0 = add a.1 b.2
t1 = add c.3 d.4
t2 = mul t0 t1
print t2
t0 = add t0 1
t1 = add t1 1
ifTrue t1 goto L0
t0 = 999
L0:
print t0
print t1
print b.2
