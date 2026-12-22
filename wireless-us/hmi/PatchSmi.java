import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.jar.JarEntry;
import java.util.jar.JarFile;
import java.util.jar.JarOutputStream;
import java.util.zip.ZipEntry;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.Opcodes;
import org.objectweb.asm.tree.*;
import org.objectweb.asm.tree.analysis.Analyzer;
import org.objectweb.asm.tree.analysis.BasicVerifier;

/**
 * Adds CN MU0815 SMI evidence hooks and the Pcm4acWirelessFix transition fixes
 * to a callback add-on JAR: static calls at the entry of each listed stock
 * method, plus deactivateDevice() call sites in AutomaticDeviceActivator
 * routed through Pcm4acWirelessFix.autoDeactivate. Each stock class is pinned by
 * SHA-256; nothing else in the class changes.
 *
 * terminalmode's BTDSIController (a DSIBluetooth listener that subscribes
 * only to BTSTATE) is also subscribed to the trusted-device list, and its
 * empty updateTrustedDevices feeds Pcm4acBluetoothProbe, which asks the wireless
 * daemon to probe a newly bonded phone for CarPlay. The updated probe helper
 * replaces the one already in the input add-on.
 *
 * Usage: PatchSmi stock.jar input-addon.jar probe-classes-dir output.jar
 */
public final class PatchSmi implements Opcodes {
    private static final String HELPER = "local/pcm4/Pcm4acSmiProbe";
    private static final String FIX = "local/pcm4/Pcm4acWirelessFix";
    private static final String BTPROBE = "local/pcm4/Pcm4acBluetoothProbe";
    /** 0.6.16: the wireless CarPlay pairing window (one class, no inner classes). */
    private static final String PAIR = "local/pcm4/Pcm4acPairWindow";
    private static final String SDS_HANDLER = "Lde/audi/app/sdsmanager/apps/terminalmode/ITerminalModeSDSHandler;";
    private static final String[] BTPROBE_CLASSES = { BTPROBE, BTPROBE + "$Event", BTPROBE + "$Later" };  // 0.6.13 Later
    private static final String CONTROL_TYPE = "de/audi/app/terminalmode/device/TMDeviceControl";
    private static final String CONTROL = "L" + CONTROL_TYPE + ";";
    private static final String DEVICE = "Lde/audi/app/terminalmode/device/TMDevice;";
    private static final String MACHINE = "Lde/audi/atip/utils/statemachine/StateMachine;";
    private static final String READY = CONTROL_TYPE + "$SM$BaseState$DiscoveredState$ReadyForConnect";
    private static final String DISCOVERED = CONTROL_TYPE + "$SM$BaseState$DiscoveredState";
    private static final String BASE = CONTROL_TYPE + "$SM$BaseState";
    private static final String SM = CONTROL_TYPE + "$SM";
    private static final String BUSY = DISCOVERED + "$Busy";
    private static final String ACTIVE = BUSY + "$SubsystemActive";
    private static final String ACTIVATING = ACTIVE + "$ActivatingSubsystem";
    /** Synthetic outer-instance accessors ReadyForConnect -> TMDeviceControl, checked against stock. */
    private static final String[][] CHAIN = {
        { DISCOVERED, "access$2200", BASE, "this$2" },
        { BASE, "access$400", SM, "this$1" },
        { SM, "access$500", CONTROL_TYPE, "this$0" },
    };
    /** ActivatingSubsystem.this$5 -> SubsystemActive -> Busy -> DiscoveredState, then CHAIN. */
    private static final String[][] ACTIVATING_CHAIN = {
        { ACTIVE, "access$3600", BUSY, "this$4" },
        { BUSY, "access$3000", DISCOVERED, "this$3" },
    };
    private static final String TM = "de/audi/app/terminalmode/";
    private static final String STATE = TM + "device/TMDeviceControl$SM$BaseState$";
    private static final String MESSAGE = "(Lde/audi/atip/utils/statemachine/Message;)V";
    private static final String PHYSICAL = "(L" + TM + "device/PhysicalDevice;)V";

    private static final class Hook {
        final String method, desc, kind;

        Hook(String method, String desc, String kind) {
            this.method = method;
            this.desc = desc;
            this.kind = kind;
        }
    }

    private static final Map<String, String> STOCK = new LinkedHashMap<>();
    private static final Map<String, List<Hook>> HOOKS = new LinkedHashMap<>();

    private static void target(String name, String sha256, Hook... hooks) {
        STOCK.put(name, sha256);
        List<Hook> list = new ArrayList<>();
        for (Hook hook : hooks) list.add(hook);
        HOOKS.put(name, list);
    }

    static {
        target(TM + "dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController$SmartphoneIntegrationDSIListener",
            "4d08f9f1cd123023c969af9ff8d26190373aa2049a47c0baa99dc810dbb28dd0",
            new Hook("updateDiscoveredDevices", "([Lorg/dsi/ifc/smartphoneintegration/Device;I)V", "devices"),
            new Hook("updateDeviceConnectionState", "(IIII)V", "connection"));
        target(TM + "device/TMDeviceControl",
            "86c4f9e4fa425690f6463f2ea9d73f528cbdc3c09402a22341270910ba90b310",
            new Hook("setConnectionStateByDSIState", "(I)V", "dsiState"),
            new Hook("setConnectionStateByDSIState", "(I)V", "fix-observe"),
            new Hook("deactivateDevice", "()V", "fix-deactivating"));
        target(STATE + "NotDiscoveredState",
            "37147199b66f1cc9a3bae4243a7587a326f0fa98bb951d3e22ffef2d0f072e7a",
            new Hook("enter", MESSAGE, "NotDiscovered.enter"),
            new Hook("deviceDiscovered", PHYSICAL, "NotDiscovered.deviceDiscovered"),
            new Hook("deviceDiscoveredDebounced", PHYSICAL, "NotDiscovered.deviceDiscoveredDebounced"));
        target(STATE + "DiscoveredState",
            "0847dc0f2061ab9d034b7956ccdd920ce051526cabeef15043477cb18bf1da1b",
            new Hook("enter", MESSAGE, "Discovered.enter"));
        target(STATE + "DiscoveredState$ReadyForConnect",
            "71ceb647416846231cab0ea5d3863f4d57c1816c439f7de58276e19ad0e1e636",
            new Hook("enter", MESSAGE, "ReadyForConnect.enter"),
            new Hook("enter", MESSAGE, "fix-ready-enter"),
            new Hook("activate", "()V", "ReadyForConnect.activate"),
            new Hook("activate", "()V", "fix-ready-activate"),
            new Hook("connectionStateConnected", "()V", "ReadyForConnect.connectionStateConnected"),
            new Hook("connectionStateConnected", "()V", "fix-ready-connected"),
            new Hook("connectionStateDisconnected", "()V", "ReadyForConnect.connectionStateDisconnected"));
        target(STATE + "DiscoveredState$Busy",
            "e9fc822258d2ad5e9d10bad861ffb79a7b71c0dc3d67322aa5e966456c8e024f",
            new Hook("deviceNotDiscovered", "()V", "Busy.deviceNotDiscovered"),
            new Hook("deviceNotDiscovered", "()V", "fix-stale-gone"));
        target(STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem",
            "9d35beeae2d80cf4f93418bf1e87849a22f4f50a9abdd57a006f9d5348fe057f",
            new Hook("enter", MESSAGE, "ActivatingSubsystem.enter"),
            new Hook("connectionStateStarted", "()V", "ActivatingSubsystem.connectionStateStarted"),
            new Hook("timeout", "(Ljava/lang/String;)V", "ActivatingSubsystem.timeout"),
            new Hook("enter", MESSAGE, "fix-activation-timeout"));
        target(TM + "smartphone/carplay/CarPlayDSIManager",
            "c6180e6dcf91b1a8b8e0f548b5ae8988b0cc81be2863f5da228825c4290a9490",
            new Hook("activate", "()V", "CarPlayDSIManager.activate"));
        target(TM + "hmi/NewDeviceHMIHandler",
            "af1d175d074551e5b5b3c5b055a811f884cf58be3dae836cb171fe55360d06be",
            new Hook("readyForActivation", "(" + DEVICE + ")V", "fix-popup"));
        target(TM + "AutomaticDeviceActivator$EventListener",
            "ee77fa3f3fc25571317303c2068bf1168590b75deb5d04145908658cb053e009",
            new Hook("readyForActivation", "(" + DEVICE + ")V", "fix-auto-deactivate"));
        target(TM + "AutomaticDeviceActivator$LastModeTracker",
            "9827ac41d497e7b3e60d9a1f5ff9412d4eaea7e99db478ca1334c22f5c682984",
            new Hook("readyForActivation", "(" + DEVICE + ")V", "fix-auto-deactivate"));
        target(TM + "smartphone/AbstractDSISmartphoneManager",
            "1b7d25b3884fb79c811b67bfb45ce9b5edbb3b5d393d80cf6761f37b37aacd9f",
            new Hook("dsiAvailable", "()V", "fix-dsi-available"),
            new Hook("dsiUnavailable", "()V", "fix-dsi-unavailable"));
        target(TM + "SmartphoneManager",
            "736cf50b2886968a757c6a6008d3312bd8797d88ae083f8f4eb9d80b5af960cb",
            new Hook("updateDSIState", "(Z)V", "fix-update-dsi"));
        // 0.6.12: Now Playing evidence. The CarPlay page is fed only by these
        // two handlers; the cluster listens only while audio focus is held.
        target(TM + "hmi/CurrentPlayingTrackHandler",
            "ab85c70ca4a231ea395c2d7a232b2eac94b41a67a7cdcf8d5adc3b306b41c42e",
            new Hook("updateNowPlayingData", "(L" + TM + "events/TrackDataChangedEvent;)V", "np-track"),
            new Hook("updatePlayPosition", "(L" + TM + "events/TrackPlayPositionEvent;)V", "np-position"));
        target(TM + "combi/TerminalModeBapCombi$AudioStateListener",
            "3465dccfaadaf2b5e079808dcc6bb98f1fbb0cd3759702e7ef23eff86cbd9337",
            new Hook("audioFocusChanged", "(Z)V", "np-focus"));
        target(TM + "bt/dsi/BTDSIController",
            "686bc1d87e7af224d2a85f0644a9630251bc73b89af318c6c78f31e6eaa9605a",
            new Hook("addDSIService", "(Lorg/dsi/ifc/base/DSIBase;)V", "bt-subscribe"),
            new Hook("updateTrustedDevices", "([Lorg/dsi/ifc/bluetooth/TrustedDevice;I)V", "bt-trusted"),
            new Hook("updateUserFriendlyName", "(Ljava/lang/String;I)V", "bt-name"),
            new Hook("updateReconnectIndicator", "(Lorg/dsi/ifc/bluetooth/ReconnectInfo;I)V", "bt-reconnect"),
            new Hook("updateBTState", "(II)V", "bt-state"),
            // 0.6.16: stock accessible mode for the pairing window (both stock bodies are empty).
            new Hook("updateAccessibleMode", "(IZI)V", "bt-access"),
            new Hook("responseSetAccessibleMode", "(I)V", "bt-access-response"));
        // 0.6.16: voice-stalk long press (PTT_LONG) opens the pairing window when no
        // CarPlay device is active; the stock handling always runs afterwards.
        // Byte-identical in the CN MU0815 and US MU1476 JXE conversions.
        target("de/audi/app/sdsmanager/SDSHMIListener",
            "cd8d70f12d8c3713aa2a4abcfc3d7680f87b0d9c68994cc6ffc4e48eb8cfc93e",
            new Hook("keyPressed", "(III)V", "sds-key"));
    }

    private static byte[] read(JarFile jar, JarEntry entry) throws Exception {
        try (InputStream stream = jar.getInputStream(entry)) {
            java.io.ByteArrayOutputStream data = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int size; (size = stream.read(buffer)) != -1;) data.write(buffer, 0, size);
            return data.toByteArray();
        }
    }

    private static void write(JarOutputStream jar, String name, byte[] data) throws Exception {
        ZipEntry entry = new ZipEntry(name);
        entry.setTime(315532800000L);
        jar.putNextEntry(entry);
        jar.write(data);
        jar.closeEntry();
    }

    private static String sha256(byte[] data) throws Exception {
        StringBuilder digest = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(data)) {
            digest.append(String.format("%02x", b & 255));
        }
        return digest.toString();
    }

    private static InsnList call(Hook hook) {
        InsnList code = new InsnList();
        if (hook.kind.equals("devices")) {
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "devices",
                "([Lorg/dsi/ifc/smartphoneintegration/Device;I)V", false));
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "devices",
                "([Lorg/dsi/ifc/smartphoneintegration/Device;)V", false));
        } else if (hook.kind.equals("fix-observe")) {
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new FieldInsnNode(GETFIELD, CONTROL_TYPE, "sm", MACHINE));
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "observe", "(" + CONTROL + MACHINE + "I)V", false));
        } else if (hook.kind.equals("fix-deactivating")) {
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "deactivating", "(" + CONTROL + ")V", false));
        } else if (hook.kind.equals("fix-ready-enter")) {
            code.add(readyControl());
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "readyEntered", "(" + CONTROL + ")V", false));
        } else if (hook.kind.equals("fix-ready-activate")) {
            LabelNode stock = new LabelNode();
            code.add(readyControl());
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "resumeLive", "(" + CONTROL + ")Z", false));
            code.add(new JumpInsnNode(IFEQ, stock));
            code.add(new InsnNode(RETURN));
            code.add(stock);
        } else if (hook.kind.equals("fix-ready-connected")) {
            LabelNode stock = new LabelNode();
            code.add(readyControl());
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "holdConnected", "(" + CONTROL + ")Z", false));
            code.add(new JumpInsnNode(IFEQ, stock));
            code.add(new InsnNode(RETURN));
            code.add(stock);
        } else if (hook.kind.equals("fix-stale-gone")) {
            LabelNode stock = new LabelNode();
            code.add(busyControl());
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "staleGone", "(" + CONTROL + ")Z", false));
            code.add(new JumpInsnNode(IFEQ, stock));
            code.add(new InsnNode(RETURN));
            code.add(stock);
        } else if (hook.kind.equals("bt-state")) {
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new MethodInsnNode(INVOKESTATIC, BTPROBE, "btState", "(II)V", false));
        } else if (hook.kind.equals("bt-access")) {
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new VarInsnNode(ILOAD, 3));
            code.add(new MethodInsnNode(INVOKESTATIC, PAIR, "accessibleMode", "(IZI)V", false));
        } else if (hook.kind.equals("bt-access-response")) {
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, PAIR, "accessibleResponse", "(I)V", false));
        } else if (hook.kind.equals("sds-key")) {
            // The handler field is read here (this is never null) and passed as an
            // Object; the helper calls isTerminalModeDeviceActive inside its own try.
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new FieldInsnNode(GETFIELD, "de/audi/app/sdsmanager/SDSHMIListener", "terminalModeSDSHandler", SDS_HANDLER));
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, PAIR, "sdsKey", "(Ljava/lang/Object;I)V", false));
        } else if (hook.kind.equals("bt-reconnect")) {
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new MethodInsnNode(INVOKESTATIC, BTPROBE, "reconnectIndicator",
                "(Lorg/dsi/ifc/bluetooth/ReconnectInfo;I)V", false));
        } else if (hook.kind.equals("fix-popup")) {
            LabelNode stock = new LabelNode();
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "skipPopup", "(" + DEVICE + ")Z", false));
            code.add(new JumpInsnNode(IFEQ, stock));
            code.add(new InsnNode(RETURN));
            code.add(stock);
        } else if (hook.kind.equals("fix-dsi-available") || hook.kind.equals("fix-dsi-unavailable")) {
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new InsnNode(hook.kind.equals("fix-dsi-available") ? ICONST_1 : ICONST_0));
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "dsi", "(Ljava/lang/Object;Z)V", false));
        } else if (hook.kind.equals("fix-update-dsi")) {
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "updateDsiState", "(Ljava/lang/Object;Z)V", false));
        } else if (hook.kind.equals("bt-subscribe")) {
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new VarInsnNode(ALOAD, 0));
            code.add(new MethodInsnNode(INVOKESTATIC, BTPROBE, "subscribe",
                "(Lorg/dsi/ifc/base/DSIBase;Lorg/dsi/ifc/base/DSIListener;)V", false));
        } else if (hook.kind.equals("bt-trusted")) {
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new MethodInsnNode(INVOKESTATIC, BTPROBE, "trustedDevices",
                "([Lorg/dsi/ifc/bluetooth/TrustedDevice;I)V", false));
        } else if (hook.kind.equals("bt-name")) {
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new VarInsnNode(ILOAD, 2));
            code.add(new MethodInsnNode(INVOKESTATIC, BTPROBE, "userFriendlyName",
                "(Ljava/lang/String;I)V", false));
        } else if (hook.kind.equals("connection")) {
            for (int slot = 1; slot <= 4; slot++) code.add(new VarInsnNode(ILOAD, slot));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "connection", "(IIII)V", false));
        } else if (hook.kind.equals("np-track")) {
            code.add(new VarInsnNode(ALOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "npTrack",
                "(L" + TM + "events/TrackDataChangedEvent;)V", false));
        } else if (hook.kind.equals("np-position")) {
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "npPosition", "()V", false));
        } else if (hook.kind.equals("np-focus")) {
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "npFocus", "(Z)V", false));
        } else if (hook.kind.equals("dsiState")) {
            code.add(new VarInsnNode(ILOAD, 1));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "dsiState", "(I)V", false));
        } else {
            code.add(new LdcInsnNode(hook.kind));
            code.add(new MethodInsnNode(INVOKESTATIC, HELPER, "mark", "(Ljava/lang/String;)V", false));
        }
        return code;
    }

    /** ReadyForConnect.this$3 -> DiscoveredState -> BaseState -> SM -> TMDeviceControl. */
    private static InsnList readyControl() {
        InsnList code = new InsnList();
        code.add(new VarInsnNode(ALOAD, 0));
        code.add(new FieldInsnNode(GETFIELD, READY, "this$3", "L" + DISCOVERED + ";"));
        for (String[] link : CHAIN) {
            code.add(new MethodInsnNode(INVOKESTATIC, link[0], link[1],
                "(L" + link[0] + ";)L" + link[2] + ";", false));
        }
        return code;
    }

    /** Busy.this$3 -> DiscoveredState -> BaseState -> SM -> TMDeviceControl. */
    private static InsnList busyControl() {
        InsnList code = new InsnList();
        code.add(new VarInsnNode(ALOAD, 0));
        code.add(new FieldInsnNode(GETFIELD, BUSY, "this$3", "L" + DISCOVERED + ";"));
        for (String[] link : CHAIN) {
            code.add(new MethodInsnNode(INVOKESTATIC, link[0], link[1],
                "(L" + link[0] + ";)L" + link[2] + ";", false));
        }
        return code;
    }

    /** ActivatingSubsystem -> TMDeviceControl, the same accessors stock enter() uses. */
    private static InsnList activatingControl() {
        InsnList code = new InsnList();
        code.add(new VarInsnNode(ALOAD, 0));
        code.add(new FieldInsnNode(GETFIELD, ACTIVATING, "this$5", "L" + ACTIVE + ";"));
        for (String[] link : ACTIVATING_CHAIN) {
            code.add(new MethodInsnNode(INVOKESTATIC, link[0], link[1],
                "(L" + link[0] + ";)L" + link[2] + ";", false));
        }
        for (String[] link : CHAIN) {
            code.add(new MethodInsnNode(INVOKESTATIC, link[0], link[1],
                "(L" + link[0] + ";)L" + link[2] + ";", false));
        }
        return code;
    }

    /** Pass the single 10 s ACTIVATING_SUBSYSTEM_TIMEOUT delay through Pcm4acWirelessFix. */
    private static void routeActivationTimeout(String name, MethodNode method) {
        int routed = 0;
        for (AbstractInsnNode insn : method.instructions.toArray()) {
            if (!(insn instanceof LdcInsnNode) || !Long.valueOf(10000L).equals(((LdcInsnNode) insn).cst)) continue;
            AbstractInsnNode next = insn.getNext();
            while (next != null && next.getOpcode() < 0) next = next.getNext();
            AbstractInsnNode previous = insn.getPrevious();
            while (previous != null && previous.getOpcode() < 0) previous = previous.getPrevious();
            if (!(next instanceof MethodInsnNode) || !((MethodInsnNode) next).name.equals("sendMessageDelayed")
                    || !((MethodInsnNode) next).owner.equals(SM) || !((MethodInsnNode) next).desc.equals("(ILjava/lang/Object;J)V")
                    || !(previous instanceof LdcInsnNode) || !"ACTIVATING_SUBSYSTEM_TIMEOUT".equals(((LdcInsnNode) previous).cst)) continue;
            InsnList code = activatingControl();
            code.add(new MethodInsnNode(INVOKESTATIC, FIX, "activationTimeout", "(J" + CONTROL + ")J", false));
            method.instructions.insert(insn, code);
            routed++;
        }
        if (routed != 1) throw new IllegalArgumentException("Expected one activation timeout in " + name + ", found " + routed);
    }

    /** Each accessor must be exactly: aload 0, getfield <outer this$N>, areturn. */
    static void checkChain(JarFile stock) throws Exception {
        List<String[]> links = new ArrayList<>(java.util.Arrays.asList(CHAIN));
        links.addAll(java.util.Arrays.asList(ACTIVATING_CHAIN));
        for (String[] link : links) {
            ClassNode node = new ClassNode();
            new ClassReader(read(stock, stock.getJarEntry(link[0] + ".class"))).accept(node, ClassReader.SKIP_DEBUG);
            boolean found = false;
            for (MethodNode method : node.methods) {
                if (!method.name.equals(link[1])) continue;
                List<AbstractInsnNode> real = new ArrayList<>();
                // Pseudo-instructions and the JXE conversion's trailing nops do not count.
                for (AbstractInsnNode insn : method.instructions.toArray()) if (insn.getOpcode() > NOP) real.add(insn);
                found = method.desc.equals("(L" + link[0] + ";)L" + link[2] + ";") && real.size() == 3
                    && real.get(0).getOpcode() == ALOAD && real.get(1) instanceof FieldInsnNode
                    && ((FieldInsnNode) real.get(1)).name.equals(link[3])
                    && ((FieldInsnNode) real.get(1)).owner.equals(link[0]) && real.get(2).getOpcode() == ARETURN;
            }
            if (!found) throw new IllegalArgumentException("Unexpected accessor " + link[0] + "." + link[1]);
        }
    }

    /** Route every TMDeviceControl.deactivateDevice() call in this method through Pcm4acWirelessFix. */
    private static void routeDeactivate(String name, MethodNode method) {
        int routed = 0;
        for (AbstractInsnNode insn : method.instructions.toArray()) {
            if (insn instanceof MethodInsnNode) {
                MethodInsnNode call = (MethodInsnNode) insn;
                if (call.getOpcode() == INVOKEVIRTUAL && call.owner.equals(CONTROL_TYPE)
                        && call.name.equals("deactivateDevice") && call.desc.equals("()V")) {
                    method.instructions.set(call, new MethodInsnNode(INVOKESTATIC, FIX, "autoDeactivate",
                        "(" + CONTROL + ")V", false));
                    routed++;
                }
            }
        }
        if (routed != 1) throw new IllegalArgumentException("Expected one deactivateDevice call in " + name + ", found " + routed);
    }

    static byte[] patch(String name, byte[] input) throws Exception {
        if (!STOCK.get(name).equals(sha256(input))) {
            throw new IllegalArgumentException("Unexpected CN stock class " + name);
        }
        ClassNode node = new ClassNode();
        new ClassReader(input).accept(node, 0);
        // 49 for most hooked classes; CurrentPlayingTrackHandler is 46 (Java 1.2).
        if (node.version < 46 || node.version > 49) throw new IllegalArgumentException("Unexpected class version in " + name);
        Map<MethodNode, InsnList> entry = new LinkedHashMap<>();
        for (Hook hook : HOOKS.get(name)) {
            MethodNode target = null;
            for (MethodNode method : node.methods) {
                if (method.name.equals(hook.method) && method.desc.equals(hook.desc)) {
                    if (target != null) throw new IllegalArgumentException("Duplicate " + hook.method + " in " + name);
                    target = method;
                }
            }
            if (target == null || (target.access & (ACC_ABSTRACT | ACC_NATIVE | ACC_STATIC)) != 0) {
                throw new IllegalArgumentException("Missing instance method " + hook.method + hook.desc + " in " + name);
            }
            if (hook.kind.equals("fix-auto-deactivate")) {
                routeDeactivate(name, target);
            } else if (hook.kind.equals("fix-activation-timeout")) {
                routeActivationTimeout(name, target);
            } else {
                if (!entry.containsKey(target)) entry.put(target, new InsnList());
                entry.get(target).add(call(hook)); // in listed order
            }
        }
        for (Map.Entry<MethodNode, InsnList> code : entry.entrySet()) code.getKey().instructions.insert(code.getValue());
        for (MethodNode method : node.methods) {
            method.maxStack = Math.max(method.maxStack, 8);
            new Analyzer<>(new BasicVerifier()).analyze(node.name, method);
        }
        // The car's J9 loads add-on classes as Java 1.4 (every class in the
        // working Alt Screen add-on is major 48, including ones that are 49 in
        // the JXE). These classes use no 1.5-only bytecode (class literals);
        // ASM writes ACC_SYNTHETIC as a Synthetic attribute below 1.5.
        for (MethodNode method : node.methods) {
            for (java.util.ListIterator<AbstractInsnNode> i = method.instructions.iterator(); i.hasNext();) {
                AbstractInsnNode insn = i.next();
                if (insn instanceof LdcInsnNode && ((LdcInsnNode) insn).cst instanceof org.objectweb.asm.Type) {
                    throw new IllegalArgumentException("Class literal needs Java 5 in " + name + "." + method.name);
                }
            }
        }
        node.version = V1_4;
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        Map<String, byte[]> patched = new LinkedHashMap<>();
        try (JarFile stock = new JarFile(args[0])) {
            checkChain(stock);
            for (String name : STOCK.keySet()) {
                JarEntry entry = stock.getJarEntry(name + ".class");
                if (entry == null) throw new IllegalArgumentException("Missing stock class " + name);
                patched.put(name, patch(name, read(stock, entry)));
            }
        }
        Path output = Paths.get(args[3]);
        try (JarFile addon = new JarFile(args[1]);
                JarOutputStream result = new JarOutputStream(
                    Files.newOutputStream(output, StandardOpenOption.CREATE_NEW))) {
            int btprobes = 0;
            for (Enumeration<JarEntry> entries = addon.entries(); entries.hasMoreElements();) {
                JarEntry entry = entries.nextElement();
                String name = entry.getName();
                if (name.startsWith(HELPER) || name.startsWith(FIX) || name.startsWith(TM) || name.startsWith(PAIR)
                        || name.startsWith("de/audi/app/sdsmanager/")) {
                    throw new IllegalArgumentException("SMI hooks already installed in input add-on: " + name);
                }
                if (name.startsWith(BTPROBE)) {
                    btprobes++;
                    continue; // replaced below by the build's helper
                }
                write(result, name, read(addon, entry));
            }
            if (btprobes != BTPROBE_CLASSES.length) {
                throw new IllegalArgumentException("Input add-on lacks the CN Bluetooth probe helper");
            }
            for (String name : BTPROBE_CLASSES) {
                write(result, name + ".class", Files.readAllBytes(Paths.get(args[2], name + ".class")));
            }
            for (Map.Entry<String, byte[]> entry : patched.entrySet()) {
                write(result, entry.getKey() + ".class", entry.getValue());
            }
            write(result, HELPER + ".class", Files.readAllBytes(Paths.get(args[2], HELPER + ".class")));
            write(result, FIX + ".class", Files.readAllBytes(Paths.get(args[2], FIX + ".class")));
            write(result, PAIR + ".class", Files.readAllBytes(Paths.get(args[2], PAIR + ".class")));
        }
    }
}
