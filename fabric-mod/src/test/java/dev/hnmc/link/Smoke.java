package dev.hnmc.link;
public class Smoke {
    public static void main(String[] a) {
        try (SharedMemory m = SharedMemory.open(Layout.MAPPING_NAME)) {
            System.out.println("created=" + m.created + " ready=" + m.ready() + " ms=" + Posix.monotonicMs());
            m.putLongRelease(Layout.H_MC_HEARTBEAT, Posix.monotonicMs());
        }
        System.out.println("shmName=" + Posix.shmName("Local\\HelloNeighborMC_v0"));
    }
}
