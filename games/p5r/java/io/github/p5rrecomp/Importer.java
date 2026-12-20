package io.github.p5rrecomp;

/** The import on the phone (games/p5r/import/p5r_import_jni.cpp): only in ImportActivity's process. */
final class Importer {
    static {
        System.loadLibrary("p5rimport");
    }

    /** Blocking: 0 when the shaders are ready in dataDir/spirv, else see error(). */
    static native int run(int nspFd, String nspName, String keysPath, String titleKeysPath, String dataDir, String workDir,
                          int jobs);

    /** Blocking: optimizes, deduplicates, and packs existing loose dataDir/spirv/*.spv into shaders.pak. */
    static native int pack(String dataDir, int jobs);

    /** Blocking: extracts localized Thieves Den award metadata & icons_96.bin from the player's NSP into outDir. */
    static native int extractAchievements(int nspFd, String nspName, String keysPath, String titleKeysPath,
                                          String outDir, String lang);

    /** {phase, done, total}: 1 opening, 2 extracting, 3 translating, 4 optimizing/packing, 5 cleaning, 6 done. */
    static native int[] progress();

    static native String error();

    static native String summary();

    private Importer() {}
}
