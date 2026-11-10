.PHONY: all deps stm32 uno clean
all:
	sh scripts/build_all.sh
deps:
	python3 scripts/fetch_cmsis.py
stm32:
	$(MAKE) -C firmware/stm32 NODE=1
	$(MAKE) -C firmware/stm32 NODE=2
	$(MAKE) -C firmware/stm32 NODE=3
uno:
	$(MAKE) -C firmware/uno
clean:
	rm -rf build
