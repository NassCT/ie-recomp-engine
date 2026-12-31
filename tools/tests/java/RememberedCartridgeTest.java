package io.github.nassct.ierecomp;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;

public final class RememberedCartridgeTest {
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
    private static String hash(char digit) { return String.format(Locale.ROOT, "%064d",0).replace('0',digit); }

    public static void main(String[] args) throws Exception {
        File noBackup = new File(args[0], "no_backup");
        check(noBackup.mkdirs(), "private test directory");
        File markers = new File(noBackup, "cartridge-links");
        RememberedCartridge links = new RememberedCartridge(noBackup);
        String a = "content://test.documents/document/primary%3ADownload%2Fcartridge.3ds";
        String b = "content://test.documents/document/primary%3ADownload%2Fother.3ds";
        String first = hash('a'), second = hash('b');
        Set<String> grants = new HashSet<String>();
        RememberedCartridge.PermissionCheck allowed = grants::contains;

        check(links.recall("AXGP", first, allowed) == null, "nothing remembered before verification");
        check(!links.storeVerified("AXGP", first, a, allowed) && !markers.exists(), "one-shot permission not persisted");
        grants.add(a);
        check(links.recall("AXGP", first, allowed) == null, "taking a grant alone is not an association");
        check(links.storeVerified("AXGP", first, a, allowed), "verified and persisted");
        links = new RememberedCartridge(noBackup); // another process/reopen
        check(a.equals(links.recall("AXGP", first.toUpperCase(Locale.ROOT), allowed)), "persistent and canonical hash");
        check(links.recall("AXGZ", first, allowed) == null, "edition isolated");
        check(links.recall("AXGP", second, allowed) == null, "changed cartridge hash asks again");
        check(markers.listFiles().length == 1, "one atomic marker, no temporary copy");
        File marker = new File(markers, "AXGP-" + first + ".uri");
        check(marker.isFile() && new String(Files.readAllBytes(marker.toPath()), StandardCharsets.UTF_8).equals(a), "URI only in private marker");

        grants.add(b);
        check(links.storeVerified("AXGP", first, b, allowed), "replace on a successful new choice");
        links.forgetMatching("AXGP", first, a);
        check(b.equals(links.recall("AXGP", first, allowed)), "an old launch cannot forget a replacement");
        links.forgetMatching("AXGP", first, b);
        check(links.recall("AXGP", first, allowed) == null && !marker.exists(), "hash/read failure clears association");
        check(links.storeVerified("AXGP", first, a, allowed), "verified again");
        check(links.storeVerified("AXBP", second, b, allowed), "other edition association");
        grants.remove(a);
        check(links.recall("AXGP", first, allowed) == null && !marker.exists(), "revoked grant requires picker");
        grants.add(a);
        check(links.recall("AXGP", first, allowed) == null, "regrant does not resurrect unverified old marker");
        check(b.equals(links.recall("AXBP", second, allowed)), "other edition unchanged");
        links.forget("AXBP", second);
        check(links.recall("AXBP", second, allowed) == null && grants.contains(b), "explicit change doesn't revoke other uses of SAF grant");

        String file = "file:///storage/emulated/0/Download/cart.3ds";
        grants.add(file);
        check(!links.storeVerified("AXGP", first, file, allowed), "never remember file paths");
        check(!links.storeVerified("../AXGP", first, a, allowed) && !links.storeVerified("AXGP", "../bad", a, allowed), "safe marker keys");
        check(!links.storeVerified("AXGP", first, "content:///no-authority", allowed), "invalid provider");
        Files.write(marker.toPath(), new byte[9000]);
        check(links.recall("AXGP", first, allowed) == null && !marker.exists(), "oversized marker is safely forgotten");
        Files.write(marker.toPath(), "not a URI".getBytes(StandardCharsets.UTF_8));
        check(links.recall("AXGP", first, allowed) == null && !marker.exists(), "corrupt marker is safely forgotten");
        check(new File(args[0], "files").exists() == false, "nothing written to backed-up files");
        System.out.println("ok");
    }
}
