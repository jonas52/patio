CC ?= cc
CFLAGS = -std=gnu11 -O2 -Wall -Wno-unused-function

.PHONY: app windows install ui test test-engine test-ui screenshots format clean

app:
	bash install.sh --build-only

windows:
	bash scripts/build-windows.sh

install:
	bash install.sh

ui:
	bash scripts/build-ui.sh build/ui

test: test-engine test-ui

test-engine:
	mkdir -p build
	$(CC) $(CFLAGS) tests/engine_test.c -o build/engine_test -lm -lpthread
	./build/engine_test

test-ui: ui
	$(CC) $(CFLAGS) tests/remote_server.c -o build/remote_server -lpthread
	python3 -m pytest -q tests

screenshots: test-ui
	python3 scripts/graphics.py
	python3 scripts/screenshots.py

format:
	clang-format -i src/*.h src/*.m src/windows/*.h src/windows/*.c tests/*.c
	npx prettier@3 --write ui tests/fake_app.js

clean:
	rm -rf build
