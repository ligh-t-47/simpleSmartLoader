#Compile the launch.c by linking it with the lib_simpleloader.so

#Provide the command for cleanup

all:
	gcc -m32 -o ../bin/launch launch.c -I../loader -L../bin -l:lib_simpleloader.so -Wl,-rpath,'$$ORIGIN'

clean:
	rm -f ../bin/launch
