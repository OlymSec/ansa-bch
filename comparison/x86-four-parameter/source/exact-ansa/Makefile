CC ?= cc
CFLAGS ?= -O3 -march=native -std=c99 -Wall -Wextra -Wpedantic
CPPFLAGS ?=

BUILD := build
COMMON_OBJECTS := \
	$(BUILD)/ansa_wsr_masked_field.o \
	$(BUILD)/ansa_wsr_c384.o \
	$(BUILD)/ansa_wsr_c320.o
REFERENCE_OBJECTS := \
	$(BUILD)/reference_c384.o \
	$(BUILD)/reference_c320.o

.PHONY: all check benchmark audit clean

all: $(BUILD)/correctness_harness $(BUILD)/benchmark_harness

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/ansa_wsr_masked_field.o: ansa_wsr_masked_field.c \
	ansa_wsr_masked_field.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/ansa_wsr_c384.o: ansa_wsr_c384.c ansa_wsr_masked_impl.h \
	ansa_wsr_masked_table.h ansa_wsr_masked_field.h \
	ansa1_bch38429_tables.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/ansa_wsr_c320.o: ansa_wsr_c320.c ansa_wsr_masked_impl.h \
	ansa_wsr_masked_table.h ansa_wsr_masked_field.h \
	ansa3_bch32043_tables.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/reference_c384.o: reference/ansa1/ansa_bch.c \
	reference/ansa1/ansa_bch.h reference/ansa1/param.h \
	reference/ansa1/ansa1_bch38429_tables.h \
	reference/com_lib/ansa_bch_impl.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DANSA1_BCH_LIGHT_TABLES \
		-Ireference/ansa1 -c $< -o $@

$(BUILD)/reference_c320.o: reference/ansa1536/ansa_bch.c \
	reference/ansa1536/ansa_bch.h reference/ansa1536/param.h \
	reference/ansa1536/ansa3_bch32043_tables.h \
	reference/com_lib/ansa_bch_impl.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DANSA3_BCH_LIGHT_TABLES \
		-Ireference/ansa1536 -c $< -o $@

$(BUILD)/correctness_harness.o: correctness_harness.c \
	ansa_wsr_masked_table.h ansa_wsr_masked_field.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/benchmark_harness.o: benchmark_harness.c \
	ansa_wsr_masked_table.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/correctness_harness: $(BUILD)/correctness_harness.o \
	$(COMMON_OBJECTS) $(REFERENCE_OBJECTS)
	$(CC) $(CFLAGS) $^ -o $@

$(BUILD)/benchmark_harness: $(BUILD)/benchmark_harness.o \
	$(COMMON_OBJECTS) $(REFERENCE_OBJECTS)
	$(CC) $(CFLAGS) $^ -o $@

check: $(BUILD)/correctness_harness
	./$(BUILD)/correctness_harness

benchmark: $(BUILD)/benchmark_harness
	./$(BUILD)/benchmark_harness 200 3

audit: all
	mkdir -p audit/local
	objdump -drwC $(BUILD)/ansa_wsr_masked_field.o \
		> audit/local/ansa_wsr_masked_field.objdump.txt
	objdump -drwC $(BUILD)/ansa_wsr_c384.o \
		> audit/local/ansa_wsr_c384.objdump.txt
	objdump -drwC $(BUILD)/ansa_wsr_c320.o \
		> audit/local/ansa_wsr_c320.objdump.txt
	$(CC) --version > audit/local/compiler.txt
	uname -a > audit/local/uname.txt

clean:
	rm -rf $(BUILD) audit/local
