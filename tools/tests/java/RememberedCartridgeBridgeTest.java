package io.github.nassct.ierecomp;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.UriPermission;
import android.net.Uri;
import java.io.File;
import java.util.ArrayList;
import java.util.List;

/** Runs only against the controllable Android stubs of the bridge test. */
public final class RememberedCartridgeBridgeTest {
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
    private static final String HASH = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

    private static final class Resolver extends ContentResolver {
        final List<UriPermission> grants = new ArrayList<UriPermission>();
        int takes;
        boolean refuse;
        @Override public void takePersistableUriPermission(Uri uri, int flags) {
            check(flags == Intent.FLAG_GRANT_READ_URI_PERMISSION, "read only");
            takes++;
            if (refuse) throw new SecurityException("provider refused");
            grants.add(new UriPermission(uri, true));
        }
        @Override public List<UriPermission> getPersistedUriPermissions() { return grants; }
    }

    private static final class TestContext extends Context {
        final Resolver resolver = new Resolver();
        final File noBackup;
        TestContext(File root) { noBackup = new File(root, "no_backup"); }
        @Override public File getNoBackupFilesDir() { return noBackup; }
        @Override public ContentResolver getContentResolver() { return resolver; }
    }

    public static void main(String[] args) throws Exception {
        TestContext context = new TestContext(new File(args[0]));
        GameLaunchConfig config = new GameLaunchConfig("host", "0.1.0", "arm64-v8a", "ie3ogre", "AXGP",
                "module", "data", "libie3_eur.so", "", false, "phone", "auto", 2, "3ds", HASH);
        GameLaunchConfig ds = new GameLaunchConfig("host", "0.1.65", "arm64-v8a", "ie1", "YEEF",
                "module", "data", "libie1.so", "", false, "phone", "auto", 2);
        Uri selected = Uri.parse("content://test.documents/document/primary%3Acart.3ds");
        Intent picker = new Intent().setData(selected).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        check(ModuleBridge.rememberedCartridge(context, config) == null, "picker initially needed");
        check(selected.equals(ModuleBridge.persistSelectedCartridge(context, picker)), "selected document remains available");
        check(context.resolver.takes == 1, "persist read grant on explicit picker result");
        check(ModuleBridge.rememberedCartridge(context, config) == null, "no marker before game checks entire hash");
        ModuleBridge.verifiedCartridge(context, config, selected);
        check(selected.equals(ModuleBridge.rememberedCartridge(context, config)), "valid grant and verified marker bypass picker");
        check(ModuleBridge.rememberedCartridge(context, ds) == null, "DS unaffected");
        context.resolver.grants.clear();
        check(ModuleBridge.rememberedCartridge(context, config) == null, "revoked grant invalidates marker");
        context.resolver.grants.add(new UriPermission(selected, true));
        check(ModuleBridge.rememberedCartridge(context, config) == null, "no stale marker after revocation");
        ModuleBridge.verifiedCartridge(context, config, selected);
        ModuleBridge.invalidateCartridge(context, config, selected);
        check(ModuleBridge.rememberedCartridge(context, config) == null, "game hash/read failure invalidates marker");
        ModuleBridge.verifiedCartridge(context, config, selected);
        ModuleBridge.forgetRememberedCartridge(context, config);
        check(ModuleBridge.rememberedCartridge(context, config) == null && !context.resolver.grants.isEmpty(), "explicit change asks again without revoking other grant users");
        context.resolver.grants.clear();
        context.resolver.refuse = true;
        check(selected.equals(ModuleBridge.persistSelectedCartridge(context, picker)), "one-shot read still works when provider refuses persistence");
        ModuleBridge.verifiedCartridge(context, config, selected);
        check(ModuleBridge.rememberedCartridge(context, config) == null, "temporary grant not remembered");
        int before = context.resolver.takes;
        ModuleBridge.persistSelectedCartridge(context, new Intent().setData(selected));
        ModuleBridge.persistSelectedCartridge(context, new Intent().setData(Uri.parse("file:///local/cart.3ds")).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
        check(context.resolver.takes == before, "no persisted access without explicit read grant or content provider");
        System.out.println("ok");
    }
}
