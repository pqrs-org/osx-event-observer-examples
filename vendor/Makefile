.PHONY: all update

all:
	node vendor-package-manager/src/cli.ts vendor

update:
	git submodule update --init --remote --checkout -- vendor-package-manager
	$(MAKE) all
