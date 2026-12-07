packages := deb\:amd64 deb\:arm64 rpm\:amd64 rpm\:arm64 app\:amd64 app\:arm64 dmg\:amd64 dmg\:arm64

.PHONY: help source $(packages)
.NOTPARALLEL:

help:
	@echo 'Build a package with make FORMAT:ARCH'
	@echo 'Formats: deb, rpm, app (AppImage), dmg'
	@echo 'Architectures: amd64, arm64'
	@echo 'Build only the source kit with make source'

source:
	bash scripts/package-target.sh source

$(packages):
	bash scripts/package-target.sh $(subst :, ,$@)
