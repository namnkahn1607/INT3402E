i.1 = 0
ifFalse 0 goto L0
print 900
L0:
ifFalse -1 goto L4
ifTrue 0 goto L4
L1:
i.1 = add i.1 1
t0 = gt 3 i.1
ifTrue t0 goto L1
print i.1
ifTrue -7 goto L2
L4:
print 901
L2:
goto L3
print 902
L3:
