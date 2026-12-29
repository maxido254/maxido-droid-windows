import java.util.Locale;

/**
 * Runtime identity smoke test.
 *
 * ART historically reports "Dalvik" as java.vm.name. We only print the ART
 * label when that property says Dalvik; running this class on a desktop JDK
 * must never be mistaken for an ART success.
 */
public class Main {
    public static void main(String[] args) {
        int total = 0;
        for (int i = 1; i <= 100; i++) {
            total += i;
        }

        String vmName = System.getProperty("java.vm.name", "unknown");
        String runtimeName = vmName.toLowerCase(Locale.ROOT).contains("dalvik")
                ? "ART (Dalvik)"
                : vmName;

        System.out.println("Hello from " + runtimeName + ", sum = " + total);
    }
}
