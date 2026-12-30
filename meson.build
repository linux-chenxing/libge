project('libge', 'c')

install_headers('libge.h', 'mstar_ge.h')
libge = library('ge', 'libge.c', install: true)

pkg = import('pkgconfig')
pkg.generate(libge, version : '0.0', filebase : 'libge')

# The demo drives the display through DRM/KMS, so it needs libdrm (which also
# pulls in the include path for the <drm.h> that xf86drm.h reaches for).
drm_dep = dependency('libdrm')
executable('demo', 'demo.c', link_with : libge, dependencies : drm_dep)
