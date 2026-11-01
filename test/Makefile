#Create 32-bit executable for sum.c by using the gcc flags as mentioned in the PDF
all:
	gcc -m32 -no-pie -nostdlib -o sum sum.c
	gcc -m32 -no-pie -nostdlib -o fib fib.c
#Provide the command for cleanup
clean:
	-rm -f sum
	-rm -f fib
