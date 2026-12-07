int sum = 0;
if (false) {
    print(99);
}
if (true) {
}
if (false) {
    print(99);
} else {
    print(10);
}

int i = 0;
for (i = 1; 3 >= i; i = i + 1) {
    sum = sum + i;
}
print(sum);

do {
    sum = sum + 1;
} while (false);
print(sum);

i = 0;
do {
    i = i + 1;
} while (2 > i);
print(i);
