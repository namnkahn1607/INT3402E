# Shapes produced by -O1: INT_MIN copy/print, wrapped mul literal,
# goto directly before a different label, adjacent labels, trailing label.
x.1 = -2147483648
print x.1
t0 = 0
print t0
t1 = mul 65536 65536
print t1
print -2147483648
goto L2
L0:
L1:
print 42
goto L3
L2:
print 7
ifTrue t0 goto L1
goto L0
L3:
