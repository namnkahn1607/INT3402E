int x = 4;
{
    int x = 7;
    print(x);
    {
        bool x = true;
        print(x);
    }
    x = x * 2;
    print(x);
}
print(x);

int i = 12;
for (int i = 0; 2 > i; i = i + 1) {
    {
        int i = 9;
        print(i);
    }
    print(i);
}
print(i);
