kilo: kilo.c
	mkdir -p ./build
	$(CC) kilo.c -o ./build/kilo -Wall -Wextra -pedantic -std=c99

run: kilo
	./build/kilo

clean: 
	rm ./build/kilo
