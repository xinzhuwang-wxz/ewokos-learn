DIRS = virt_uartd virt_fbdisplayd virt_keybd

all: $(DIRS)

$(DIRS):
	@$(MAKE) -C $@

clean:
	@for dir in $(DIRS); do \
		$(MAKE) -C $$dir clean; \
	done

.PHONY: all clean $(DIRS)
