CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -Wshadow -O1 -g
CORE = components/phev_v2_core
SRCS = $(CORE)/phev_v2_protocol.c $(CORE)/phev_v2_power.c $(CORE)/phev_v2_config.c $(CORE)/phev_v2_mesh.c tests/host_test.c

.PHONY: test clean
test: build-host/host_test
	./build-host/host_test

build-host/host_test: $(SRCS) $(wildcard $(CORE)/include/*.h)
	@mkdir -p build-host
	$(CC) $(CFLAGS) -I$(CORE)/include $(SRCS) -lm -o $@

clean:
	rm -rf build-host
