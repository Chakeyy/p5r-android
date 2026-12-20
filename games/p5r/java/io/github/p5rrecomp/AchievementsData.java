package io.github.p5rrecomp;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.net.Uri;
import android.os.ParcelFileDescriptor;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Iterator;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Loads persisted achievement progress (progress.json), extracted Thieves Den metadata (awards_meta.json +
 * icons/award_XX.png), and the 53 Trophy milestone entries (original factual EN/ES text with optional user override
 * via achievements/trophies_override.json). Zero copyrighted Atlus/Sony text or art lives in the APK.
 */
final class AchievementsData {
    static final int TIER_BRONZE = 0;
    static final int TIER_SILVER = 1;
    static final int TIER_GOLD = 2;
    static final int TIER_PLATINUM = 3;

    static final int TROPHY_COUNT = 53;
    static final int UNUSED_AWARD_ID = 33;

    static final int EMBLEM_CROWN = 0;
    static final int EMBLEM_PALACE = 1;
    static final int EMBLEM_MASK = 2;
    static final int EMBLEM_VELVET = 3;
    static final int EMBLEM_STAR = 4;

    static final class TrophyItem {
        final int id;
        final int tier;
        final int emblemKind;
        final boolean isSpoiler;
        String title;
        String desc;
        long unlockedAt;  // 0 = locked, 1 = synced from save, >1 = Unix seconds

        TrophyItem(int id, int tier, int emblemKind, boolean isSpoiler, String title, String desc) {
            this.id = id;
            this.tier = tier;
            this.emblemKind = emblemKind;
            this.isSpoiler = isSpoiler;
            this.title = title;
            this.desc = desc;
        }

        boolean isUnlocked() { return unlockedAt > 0; }
        String pinKey() { return "trophy:" + id; }
    }

    static final class AwardItem {
        final int id;
        final int category;  // 0=Daily Life, 1=Confidants, 2=Battle, 3=Palace
        final int type;
        final int pMedals;
        final int goal;
        final String name;
        final String desc;
        int progress;
        long unlockedAt;
        File iconFile;

        AwardItem(int id, int category, int type, int pMedals, int goal, String name, String desc, File iconFile) {
            this.id = id;
            this.category = category;
            this.type = type;
            this.pMedals = pMedals;
            this.goal = goal;
            this.name = name;
            this.desc = desc;
            this.iconFile = iconFile;
        }

        boolean isUnlocked() { return unlockedAt > 0; }
        String pinKey() { return "award:" + id; }
    }

    static final class PinnedSummary {
        final String key;
        final String title;
        final String progressText;
        final float frac;
        final boolean done;
        final TrophyItem trophy;
        final AwardItem award;

        PinnedSummary(String key, String title, String progressText, float frac, boolean done,
                      TrophyItem trophy, AwardItem award) {
            this.key = key;
            this.title = title;
            this.progressText = progressText;
            this.frac = frac;
            this.done = done;
            this.trophy = trophy;
            this.award = award;
        }
    }

    // Compact original factual milestone metadata (0..52) matching main.bin trigger indices.
    private static final int[] TROPHY_TIERS = {
        TIER_PLATINUM, // 0
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, // 1..7
        TIER_BRONZE, TIER_BRONZE, TIER_GOLD, // 8..10
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_SILVER, TIER_SILVER, // 11..15
        TIER_BRONZE, TIER_SILVER, TIER_SILVER, TIER_BRONZE, TIER_BRONZE, // 16..20
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_SILVER, // 21..25
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_SILVER, // 26..30
        TIER_BRONZE, TIER_SILVER, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, // 31..35
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, // 36..40
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, // 41..45
        TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, TIER_BRONZE, // 46..50
        TIER_BRONZE, TIER_BRONZE // 51..52
    };

    private static final int[] TROPHY_EMBLEMS = {
        EMBLEM_CROWN, // 0
        EMBLEM_PALACE, EMBLEM_PALACE, EMBLEM_PALACE, EMBLEM_PALACE, EMBLEM_PALACE, EMBLEM_PALACE, EMBLEM_PALACE, // 1..7
        EMBLEM_PALACE, EMBLEM_CROWN, EMBLEM_CROWN, // 8..10
        EMBLEM_MASK, EMBLEM_MASK, EMBLEM_STAR, EMBLEM_STAR, EMBLEM_CROWN, // 11..15
        EMBLEM_STAR, EMBLEM_STAR, EMBLEM_CROWN, EMBLEM_MASK, EMBLEM_MASK, // 16..20
        EMBLEM_STAR, EMBLEM_STAR, EMBLEM_PALACE, EMBLEM_STAR, EMBLEM_PALACE, // 21..25
        EMBLEM_MASK, EMBLEM_MASK, EMBLEM_STAR, EMBLEM_STAR, EMBLEM_CROWN, // 26..30
        EMBLEM_PALACE, EMBLEM_CROWN, EMBLEM_VELVET, EMBLEM_VELVET, EMBLEM_VELVET, // 31..35
        EMBLEM_VELVET, EMBLEM_VELVET, EMBLEM_VELVET, EMBLEM_STAR, EMBLEM_STAR, // 36..40
        EMBLEM_STAR, EMBLEM_STAR, EMBLEM_STAR, EMBLEM_STAR, EMBLEM_STAR, // 41..45
        EMBLEM_STAR, EMBLEM_STAR, EMBLEM_STAR, EMBLEM_STAR, EMBLEM_STAR, // 46..50
        EMBLEM_STAR, EMBLEM_STAR // 51..52
    };

    private static final String[] TROPHY_TITLES_EN = {
        "All Milestones Earned",
        "First Palace Cleared", "Second Palace Cleared", "Third Palace Cleared", "Fourth Palace Cleared",
        "Fifth Palace Cleared", "Sixth Palace Cleared", "Seventh Palace Cleared",
        "Mementos Depths Cleared", "Every Palace Conquered", "Journey Completed",
        "First Persona Awakened", "Team Formed", "First Request Complete", "Top Exam Score",
        "All Social Stats Maxed", "Hangout Spot Visited", "Special Bond Started", "First Bond Maxed",
        "Ally Persona Evolved", "Persona Negotiated", "First Baton Pass", "Disaster Chain Victory",
        "Grappling Hook Used", "Technical Hit Scored", "Ruler Accessory Claimed", "Treasure Demon Caught",
        "Showtime Executed", "Flowers Traded", "Stamps Redeemed", "Mementos Cognition Maxed",
        "Mementos Anomaly Found", "Reaper Defeated", "First Fusion Executed", "Group Fusion Performed",
        "Lockdown Incense Used", "Gallows Ritual Used", "Fusion Alarm Ritual", "Electric Chair Ritual",
        "Cafe Cleaned Up", "Part-Time Shift Worked", "Batting Cage Hit", "Bathhouse Heat Endured",
        "Lottery Prize Won", "Crane Game Prize Won", "Old Clothes Sold", "Darts Game Played",
        "Billiards Game Played", "Jazz Club Visited", "Temple Meditation Done", "Firearm Customized",
        "First Fish Caught", "Special Cafe Menu"
    };

    private static final String[] TROPHY_DESCS_EN = {
        "Unlock all other 52 trophy milestones.",
        "Complete the first Palace arc.", "Complete the second Palace arc.", "Complete the third Palace arc.",
        "Complete the fourth Palace arc.", "Complete the fifth Palace arc.", "Complete the sixth Palace arc.",
        "Complete the seventh Palace arc.", "Reach and clear the depths of Mementos.",
        "Complete every Palace in the game.", "Watch the ending of the story.",
        "Obtain your starter Persona.", "Officially form your team of thieves.",
        "Clear a Mementos target request.", "Finish at the top of the class on exams.",
        "Raise every social stat to maximum rank.", "Visit a hangout location with a friend.",
        "Begin a romantic relationship with a confidant.", "Reach maximum rank with any confidant.",
        "Trigger a party member's Persona evolution.", "Recruit a Persona through battle negotiation.",
        "Pass a turn in battle using Baton Pass.", "Defeat foes with a volatile enemy blast.",
        "Use the grappling hook inside a Palace.", "Land a Technical hit in combat.",
        "Collect a Palace ruler's skill accessory.", "Capture a Treasure Demon.",
        "Perform a team Showtime finisher.", "Exchange flowers at the Mementos shop.",
        "Redeem stamps inside Mementos.", "Max out every Mementos cognition upgrade.",
        "Encounter an unusual Mementos floor anomaly.", "Defeat the Reaper in Mementos.",
        "Perform a standard two-Persona fusion.", "Perform a multi-Persona group fusion.",
        "Apply incense to a Persona in lockdown.", "Strengthen a Persona via the gallows ritual.",
        "Complete a Velvet Room ritual during an alarm.", "Itemize a Persona using the electric chair.",
        "Tidy up the cafe after hours.", "Complete a shift at a part-time job.",
        "Score a hit at the batting cages.", "Stay in the bathhouse through extreme heat.",
        "Win a prize from the lottery stand.", "Win a plush prize from the crane machine.",
        "Sell old clothing at the thrift shop.", "Finish a round of darts with allies.",
        "Play a game of billiards.", "Spend an evening at the jazz club.",
        "Meditate at the temple in Kichijoji.", "Modify a firearm at the airsoft shop.",
        "Reel in a catch at the fishing pond.", "Order the special menu at the maid cafe."
    };

    private static final String[] TROPHY_TITLES_ES = {
        "Todos los hitos logrados",
        "Primer Palacio completado", "Segundo Palacio completado", "Tercer Palacio completado",
        "Cuarto Palacio completado", "Quinto Palacio completado", "Sexto Palacio completado",
        "Septimo Palacio completado", "Profundidades de Mementos", "Todos los Palacios",
        "Final completado", "Primera Persona", "Grupo formado", "Primera peticion",
        "Mejor nota en examenes", "Estadisticas sociales al maximo", "Cita en lugar especial",
        "Relacion especial iniciada", "Primer Confidente al maximo", "Evolucion de Persona aliada",
        "Persona negociada", "Primer Baton Pass", "Explosion en cadena", "Gancho usado",
        "Golpe Tecnico logrado", "Accesorio de Palacio", "Demonio del Tesoro",
        "Showtime ejecutado", "Flores intercambiadas", "Sellos canjeados",
        "Cognicion al maximo", "Anomalia en Mementos", "Segador derrotado",
        "Primera fusion", "Fusion en grupo", "Incienso en encierro",
        "Ritual de la horca", "Ritual en alarma de fusion", "Silla electrica usada",
        "Cafeteria limpia", "Trabajo a tiempo parcial", "Golpe en bateo",
        "Calor del bano resistido", "Premio de loteria", "Premio de la grua",
        "Ropa usada vendida", "Partida de dardos", "Partida de billar",
        "Club de jazz visitado", "Meditacion en el templo", "Arma personalizada",
        "Primer pez capturado", "Menu especial del cafe"
    };

    private static final String[] TROPHY_DESCS_ES = {
        "Desbloquea los otros 52 hitos de trofeo.",
        "Completa el primer Palacio.", "Completa el segundo Palacio.", "Completa el tercer Palacio.",
        "Completa el cuarto Palacio.", "Completa el quinto Palacio.", "Completa el sexto Palacio.",
        "Completa el septimo Palacio.", "Completa las profundidades de Mementos.",
        "Completa todos los Palacios del juego.", "Mira el final de la historia.",
        "Obten tu Persona inicial.", "Forma oficialmente tu grupo de ladrones.",
        "Completa una peticion en Mementos.", "Consigue la mejor puntuacion en los examenes.",
        "Sube todas las estadisticas sociales al maximo.", "Visita un lugar de ocio con un amigo.",
        "Inicia una relacion especial con un confidente.", "Lleva un confidente al rango maximo.",
        "Evoluciona la Persona de un aliado.", "Recluta una Persona negociando en combate.",
        "Usa un Baton Pass en combate.", "Derrota enemigos con una explosion en cadena.",
        "Usa el gancho en un Palacio.", "Acierta un golpe Tecnico en combate.",
        "Obten el accesorio de habilidad de un Palacio.", "Captura un Demonio del Tesoro.",
        "Realiza un ataque Showtime en combate.", "Cambia flores en la tienda de Mementos.",
        "Canjea sellos dentro de Mementos.", "Maximiza toda la cognicion de Mementos.",
        "Encuentra una anomalia en un piso de Mementos.", "Derrota al Segador en Mementos.",
        "Realiza una fusion basica de Personas.", "Realiza una fusion en grupo.",
        "Usa incienso en una Persona en encierro.", "Fortalece una Persona con la horca.",
        "Realiza un ritual durante una alarma de fusion.", "Convierte una Persona en objeto con la silla.",
        "Limpia la cafeteria al terminar el dia.", "Completa un turno en un trabajo parcial.",
        "Conecta un golpe en la jaula de bateo.", "Aguanta el calor extremo en los banos.",
        "Gana un premio en el puesto de loteria.", "Consigue un premio en la maquina de grua.",
        "Vende ropa usada en la tienda.", "Juega una partida de dardos.",
        "Juega una partida de billar.", "Pasa una noche en el club de jazz.",
        "Medita en el templo de Kichijoji.", "Personaliza un arma de fuego.",
        "Captura un pez en el estanque.", "Pide el menu especial del cafe."
    };

    final List<TrophyItem> trophies = new ArrayList<>();
    final List<AwardItem> awards = new ArrayList<>();
    String awardsLang = "";
    boolean hasAwardsMeta = false;

    static File achDir() { return new File(Launcher.dataDir(), "achievements"); }

    static File iconsDir() { return new File(achDir(), "icons"); }

    static File awardsMetaFile() { return new File(achDir(), "awards_meta.json"); }

    static File progressFile() { return new File(achDir(), "progress.json"); }

    static void ensureNoMedia() {
        File[] dirs = {achDir(), iconsDir()};
        for (File dir : dirs) {
            if (!dir.isDirectory()) continue;
            try {
                File nm = new File(dir, ".nomedia");
                if (!nm.exists()) {
                    //noinspection ResultOfMethodCallIgnored
                    nm.createNewFile();
                }
            } catch (Throwable ignored) {
            }
        }
    }

    static String currentLangCode() {
        return "es".equals(Locale.getDefault().getLanguage()) ? "ES" : "EN";
    }

    static String currentLangTag() {
        return "es".equals(Locale.getDefault().getLanguage()) ? "es" : "en";
    }

    static AchievementsData load() {
        ensureNoMedia();
        AchievementsData d = new AchievementsData();
        boolean es = "ES".equals(currentLangCode());
        for (int i = 0; i < TROPHY_COUNT; i++) {
            boolean spoiler = isSpoilerTrophy(i);
            d.trophies.add(new TrophyItem(
                    i,
                    TROPHY_TIERS[i],
                    TROPHY_EMBLEMS[i],
                    spoiler,
                    es ? TROPHY_TITLES_ES[i] : TROPHY_TITLES_EN[i],
                    es ? TROPHY_DESCS_ES[i] : TROPHY_DESCS_EN[i]));
        }

        // Optional user trophy title/description overrides
        File overrideFile = new File(achDir(), "trophies_override.json");
        if (overrideFile.canRead()) {
            try {
                String raw = readText(overrideFile);
                JSONArray arr = raw.trim().startsWith("[") ? new JSONArray(raw)
                        : new JSONObject(raw).optJSONArray("trophies");
                if (arr != null) {
                    for (int i = 0; i < arr.length(); i++) {
                        JSONObject o = arr.optJSONObject(i);
                        if (o == null) continue;
                        int id = o.optInt("id", -1);
                        if (id < 0 || id >= TROPHY_COUNT) continue;
                        TrophyItem item = d.trophies.get(id);
                        String title = o.optString("title", "");
                        String desc = o.optString("desc", "");
                        if (!title.isEmpty()) item.title = title;
                        if (!desc.isEmpty()) item.desc = desc;
                    }
                }
            } catch (Exception ignored) {
            }
        }

        // Extracted Thieves Den award metadata (from player's own NSP)
        Map<Integer, AwardItem> awardMap = new HashMap<>();
        File metaFile = awardsMetaFile();
        if (metaFile.canRead()) {
            try {
                JSONObject root = new JSONObject(readText(metaFile));
                d.awardsLang = root.optString("lang", "");
                JSONArray arr = root.optJSONArray("awards");
                if (arr != null) {
                    for (int i = 0; i < arr.length(); i++) {
                        JSONObject o = arr.optJSONObject(i);
                        if (o == null) continue;
                        int id = o.optInt("id", -1);
                        int cat = o.optInt("cat", -1);
                        if (id < 0 || id == UNUSED_AWARD_ID || cat < 0) continue;
                        File icon = new File(iconsDir(), String.format(Locale.US, "award_%02d.png", id));
                        AwardItem a = new AwardItem(
                                id,
                                cat,
                                o.optInt("typ", 0),
                                o.optInt("pmed", 0),
                                o.optInt("goal", 1),
                                o.optString("name", "Award #" + (id + 1)),
                                o.optString("desc", ""),
                                icon.canRead() ? icon : null);
                        d.awards.add(a);
                        awardMap.put(id, a);
                    }
                    d.hasAwardsMeta = !d.awards.isEmpty();
                }
            } catch (Exception ignored) {
            }
        }

        // Persisted progress written by native runtime (p5r_achievements.cpp)
        File progFile = progressFile();
        if (progFile.canRead()) {
            try {
                JSONObject root = new JSONObject(readText(progFile));
                JSONObject tro = root.optJSONObject("trophies");
                if (tro != null) {
                    Iterator<String> it = tro.keys();
                    while (it.hasNext()) {
                        String k = it.next();
                        try {
                            int id = Integer.parseInt(k);
                            long ts = tro.optLong(k, 0L);
                            if (id >= 0 && id < TROPHY_COUNT && ts > 0L) {
                                d.trophies.get(id).unlockedAt = ts;
                            }
                        } catch (NumberFormatException ignored) {
                        }
                    }
                }
                JSONObject aw = root.optJSONObject("awards");
                if (aw != null) {
                    Iterator<String> it = aw.keys();
                    while (it.hasNext()) {
                        String k = it.next();
                        try {
                            int id = Integer.parseInt(k);
                            JSONObject ao = aw.optJSONObject(k);
                            AwardItem item = awardMap.get(id);
                            if (ao != null && item != null) {
                                item.unlockedAt = Math.max(item.unlockedAt, ao.optLong("ts", 0L));
                                item.progress = Math.max(item.progress, ao.optInt("progress", 0));
                            }
                        } catch (NumberFormatException ignored) {
                        }
                    }
                }
            } catch (Exception ignored) {
            }
        }
        return d;
    }

    static boolean isSpoilerTrophy(int id) {
        return (id >= 2 && id <= 10) || id == 17 || id == 19 || id == 32;
    }

    static SharedPreferences achPrefs(Context ctx) {
        return ctx.getSharedPreferences("achievements", Context.MODE_PRIVATE);
    }

    static String getPinnedKey(Context ctx) {
        return achPrefs(ctx).getString("pinned_key", "");
    }

    static void setPinnedKey(Context ctx, String key) {
        achPrefs(ctx).edit().putString("pinned_key", key != null ? key : "").apply();
    }

    static boolean getShowSpoilers(Context ctx) {
        return achPrefs(ctx).getBoolean("show_spoilers", false);
    }

    static void setShowSpoilers(Context ctx, boolean on) {
        achPrefs(ctx).edit().putBoolean("show_spoilers", on).apply();
    }

    PinnedSummary findPinnedSummary(Context ctx) {
        String key = getPinnedKey(ctx);
        if (key == null || key.isEmpty()) return null;
        if (key.startsWith("trophy:")) {
            try {
                int id = Integer.parseInt(key.substring(7));
                if (id >= 0 && id < trophies.size()) {
                    TrophyItem tr = trophies.get(id);
                    boolean done = tr.isUnlocked();
                    int nonPlat = Math.max(0, trophiesUnlocked() - (trophies.get(0).isUnlocked() ? 1 : 0));
                    String pt = done ? "DONE!" : (id == 0 ? (nonPlat + "/52") : "0/1");
                    float fr = done ? 1f : (id == 0 ? Math.min(1f, nonPlat / 52f) : 0f);
                    return new PinnedSummary(key, tr.title, pt, fr, done, tr, null);
                }
            } catch (NumberFormatException ignored) {
            }
        } else if (key.startsWith("award:")) {
            try {
                int id = Integer.parseInt(key.substring(6));
                for (AwardItem aw : awards) {
                    if (aw.id == id) {
                        boolean done = aw.isUnlocked();
                        int cur = done ? aw.goal : Math.min(aw.progress, aw.goal);
                        String pt = done ? "DONE!" : (aw.goal > 1 ? (cur + "/" + aw.goal) : "0/1");
                        float fr = done ? 1f : (aw.goal > 0 ? Math.min(1f, (float) cur / aw.goal) : 0f);
                        return new PinnedSummary(key, aw.name, pt, fr, done, null, aw);
                    }
                }
            } catch (NumberFormatException ignored) {
            }
        }
        return null;
    }

    int trophiesUnlocked() {
        int n = 0;
        for (TrophyItem t : trophies) if (t.isUnlocked()) n++;
        return n;
    }

    int trophiesUnlockedByTier(int tier) {
        int n = 0;
        for (TrophyItem t : trophies) if (t.tier == tier && t.isUnlocked()) n++;
        return n;
    }

    int trophiesTotalByTier(int tier) {
        int n = 0;
        for (TrophyItem t : trophies) if (t.tier == tier) n++;
        return n;
    }

    int awardsUnlocked() {
        int n = 0;
        for (AwardItem a : awards) if (a.isUnlocked()) n++;
        return n;
    }

    int awardsTotal() {
        return hasAwardsMeta ? awards.size() : 52;
    }

    int totalUnlocked() {
        return trophiesUnlocked() + awardsUnlocked();
    }

    int totalCount() {
        return TROPHY_COUNT + awardsTotal();
    }

    int totalPMedalsEarned() {
        int sum = 0;
        for (AwardItem a : awards) if (a.isUnlocked()) sum += a.pMedals;
        return sum;
    }

    int totalPMedalsPossible() {
        int sum = 0;
        for (AwardItem a : awards) sum += a.pMedals;
        return sum;
    }

    boolean needsExtraction(String lang) {
        if (!hasAwardsMeta) return true;
        if (!awardsLang.isEmpty() && !awardsLang.equalsIgnoreCase(lang)) return true;
        File sampleIcon = new File(iconsDir(), "award_00.png");
        return !sampleIcon.canRead();
    }

    static Bitmap decodeIcon(File f) {
        if (f == null || !f.canRead()) return null;
        try {
            return BitmapFactory.decodeFile(f.getAbsolutePath());
        } catch (Throwable ignored) {
            return null;
        }
    }

    /**
     * Runs on a background thread: extracts localized Thieves Den metadata and all 53 icons from the user's NSP
     * via libp5rimport.so, unpacks icons_96.bin into icons/award_XX.png, and removes the temporary bin.
     * Returns null on success, or an error message on failure.
     */
    static String extractFromNsp(Context ctx, Uri nspUri, String nspName, File keysFile, File titleKeysFile,
                                 String lang) {
        if (nspUri == null) return "No game NSP selected";
        if (keysFile == null || keysFile.length() <= 0) return "prod.keys missing";
        File outDir = achDir();
        if (!outDir.isDirectory() && !outDir.mkdirs()) return "Cannot create achievements folder";
        int rc;
        try (ParcelFileDescriptor pfd = ctx.getContentResolver().openFileDescriptor(nspUri, "r")) {
            if (pfd == null) return "Cannot open game NSP";
            String tk = (titleKeysFile != null && titleKeysFile.length() > 0) ? titleKeysFile.getAbsolutePath() : "";
            rc = Importer.extractAchievements(
                    pfd.getFd(),
                    nspName != null ? nspName : "game.nsp",
                    keysFile.getAbsolutePath(),
                    tk,
                    outDir.getAbsolutePath(),
                    lang != null ? lang : "EN");
        } catch (Throwable t) {
            return t.getMessage() != null ? t.getMessage() : "Extraction failed";
        }
        if (rc != 0) {
            String err = Importer.error();
            return (err != null && !err.isEmpty()) ? err : "Extraction failed";
        }
        File bin = new File(outDir, "icons_96.bin");
        if (bin.canRead()) {
            unpackIcons(bin, iconsDir());
            //noinspection ResultOfMethodCallIgnored
            bin.delete();
        }
        return null;
    }

    private static void unpackIcons(File binFile, File outDir) {
        if (!outDir.isDirectory() && !outDir.mkdirs()) return;
        ensureNoMedia();
        try (DataInputStream in = new DataInputStream(new BufferedInputStream(new FileInputStream(binFile), 65536))) {
            byte[] magic = new byte[4];
            in.readFully(magic);
            if (magic[0] != 'P' || magic[1] != '5' || magic[2] != 'I' || magic[3] != 'C') return;
            int count = readLeInt(in);
            int dim = readLeInt(in);
            if (count <= 0 || count > 128 || dim <= 0 || dim > 256) return;
            int nPx = dim * dim;
            int[] pixels = new int[nPx];
            byte[] raw = new byte[nPx * 4];
            for (int i = 0; i < count; i++) {
                int id = in.readUnsignedByte();
                int present = in.readUnsignedByte();
                if (present == 0) continue;
                in.readFully(raw);
                for (int p = 0; p < nPx; p++) {
                    int b0 = raw[p * 4] & 0xFF;
                    int b1 = raw[p * 4 + 1] & 0xFF;
                    int b2 = raw[p * 4 + 2] & 0xFF;
                    int b3 = raw[p * 4 + 3] & 0xFF;
                    pixels[p] = (b3 << 24) | (b2 << 16) | (b1 << 8) | b0;
                }
                Bitmap bmp = Bitmap.createBitmap(pixels, dim, dim, Bitmap.Config.ARGB_8888);
                File out = new File(outDir, String.format(Locale.US, "award_%02d.png", id));
                File tmp = new File(outDir, String.format(Locale.US, "award_%02d.png.tmp", id));
                try (FileOutputStream fos = new FileOutputStream(tmp)) {
                    bmp.compress(Bitmap.CompressFormat.PNG, 90, fos);
                }
                bmp.recycle();
                if (out.exists()) //noinspection ResultOfMethodCallIgnored
                    out.delete();
                //noinspection ResultOfMethodCallIgnored
                tmp.renameTo(out);
            }
        } catch (Exception ignored) {
        }
    }

    private static int readLeInt(InputStream in) throws Exception {
        int b0 = in.read(), b1 = in.read(), b2 = in.read(), b3 = in.read();
        if ((b0 | b1 | b2 | b3) < 0) throw new java.io.EOFException();
        return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
    }

    private static String readText(File f) throws Exception {
        try (FileInputStream in = new FileInputStream(f); ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            return out.toString("UTF-8");
        }
    }

    AchievementsData() {}
}
