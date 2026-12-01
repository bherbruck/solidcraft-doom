// The bundled Freedoom Phase 1 IWAD (BSD-3-Clause; see freedoom/COPYING.txt), zlib-compressed.
// build.sh makes freedoom1.wad.z and passes its uncompressed size as FREEDOOM_WAD_LEN.

const unsigned char freedoom_z[] = {
#embed FREEDOOM_Z_PATH
};
const unsigned int freedoom_z_len = sizeof freedoom_z;
const unsigned int freedoom_wad_len = FREEDOOM_WAD_LEN;
