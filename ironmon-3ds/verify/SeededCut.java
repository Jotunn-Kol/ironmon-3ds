// ironmon-3ds oracle: runs the real randomizer (released jar) with a fixed seed and with every Kaizo step AFTER step K
// switched off, so the C port can be checked one step at a time (same cut in randomizer/upr-randomizer.c).
// Usage: java -cp PokeRandoZX.jar:. SeededCut <settings.rnqs> <input.gba> <output.gba> <seed> <K>
// K = 0: every step off (baseline: pool, logs, intro Pokemon, check value, save). K = 26: the full settings.
// Writes <output.gba> and <output.gba>.log; prints "RNG Calls: N".
import com.dabomstew.pkrandom.FileFunctions;
import com.dabomstew.pkrandom.RandomSource;
import com.dabomstew.pkrandom.Randomizer;
import com.dabomstew.pkrandom.Settings;
import com.dabomstew.pkrandom.romhandlers.Gen3RomHandler;
import com.dabomstew.pkrandom.romhandlers.RomHandler;

import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.PrintStream;
import java.lang.reflect.Method;
import java.util.ResourceBundle;

public class SeededCut {
    // Step i (1-based) is switched off by these setter calls: {setter, value}. Value "U" = the enum's UNCHANGED.
    static final String[][][] STEPS = {
        { { "setCurrentMiscTweaks", "0" } },                         // 1 applyMiscTweaks
        { { "setStandardizeEXPCurves", "false" } },                  // 2
        { { "setRandomizeWildPokemonHeldItems", "false" } },         // 3
        { { "setEvolutionsMod", "U" } },                             // 4
        { { "setBaseStatisticsMod", "U" } },                         // 5
        { { "setAbilitiesMod", "U" } },                              // 6
        { { "setChangeImpossibleEvolutions", "false" } },            // 7
        { { "setRemoveTimeBasedEvolutions", "false" } },             // 8
        { { "setStartersMod", "U" } },                               // 9
        { { "setRandomizeStartersHeldItems", "false" } },            // 10
        { { "setMovesetsMod", "U" } },                               // 11
        { { "setTmsMod", "U" } },                                    // 12
        { { "setTmsHmsCompatibilityMod", "U" } },                    // 13
        { { "setFullHMCompat", "false" } },                          // 14
        { { "setAdditionalBossTrainerPokemon", "0" } },              // 15 addTrainerPokemon
        { { "setTrainersMod", "U" }, { "setTrainersLevelModified", "false" } }, // 16
        { { "setRivalCarriesStarterThroughout", "false" } },         // 17
        { { "setTrainersForceFullyEvolved", "false" } },             // 18
        { { "setRandomizeTrainerClassNames", "false" } },            // 19
        { { "setRandomizeTrainerNames", "false" } },                 // 20
        { { "setStaticPokemonMod", "U" } },                          // 21
        { { "setUseMinimumCatchRate", "false" } },                   // 22
        { { "setWildPokemonMod", "U" }, { "setWildLevelsModified", "false" } }, // 23
        { { "setInGameTradesMod", "U" } },                           // 24
        { { "setFieldItemsMod", "U" } },                             // 25
        { { "setPickupItemsMod", "U" } },                            // 26
    };

    @SuppressWarnings({ "unchecked", "rawtypes" })
    static void apply(Settings s, String setter, String value) throws Exception {
        for (Method m : Settings.class.getDeclaredMethods()) { // enum setters are private (public ones take boolean...)
            if (!m.getName().equals(setter) || m.getParameterCount() != 1) continue;
            m.setAccessible(true);
            Class<?> t = m.getParameterTypes()[0];
            Object v;
            if (t == boolean.class) v = Boolean.parseBoolean(value);
            else if (t == int.class) v = Integer.parseInt(value);
            else if (t.isEnum()) v = Enum.valueOf((Class<Enum>) t, "U".equals(value) ? "UNCHANGED" : value);
            else continue;
            m.invoke(s, v);
            return;
        }
        throw new IllegalArgumentException("no setter " + setter);
    }

    public static void main(String[] args) throws Exception {
        Settings settings;
        try (FileInputStream in = new FileInputStream(args[0])) {
            settings = Settings.read(in);
        }
        settings.setCustomNames(FileFunctions.getCustomNames());
        int k = Integer.parseInt(args[4]);
        for (int i = k; i < STEPS.length; i++) for (String[] call : STEPS[i]) apply(settings, call[0], call[1]);
        RomHandler rom = new Gen3RomHandler.Factory().create(RandomSource.instance());
        rom.loadRom(args[1]);
        ResourceBundle bundle = ResourceBundle.getBundle("com/dabomstew/pkrandom/newgui/Bundle");
        try (PrintStream log = new PrintStream(new FileOutputStream(args[2] + ".log"), false, "UTF-8")) {
            new Randomizer(settings, rom, bundle, false).randomize(args[2], log, Long.parseLong(args[3]));
        }
        System.out.println("RNG Calls: " + RandomSource.callsSinceSeed());
    }
}
