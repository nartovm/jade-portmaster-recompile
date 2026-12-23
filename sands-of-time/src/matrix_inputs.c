uint32_t pm = BASE + 0x1000 + (r() & 0xF0u), pout = (r() & 3u) == 0 ? pm : BASE + 0x2000 + (r() & 0xF0u);
        uint32_t pdet = (r() & 1u) ? BASE + 0x3000 + (r() & 0xFCu) : 0;
        unsigned kind = r() % 8u;
        for (int i = 0; i < 16; i++) {
            float v;
            uint32_t u = r();
            switch (kind) {
            case 0: v = (float)((int32_t)u % 1000) / 37.0f; break;
            case 1: v = (float)((int32_t)(u % 5u) - 2); break;
            case 2: v = (i % 5 == 0) ? 1.0f : 0.0f; break;
            case 3: memcpy(&v, &u, 4); break;
            case 4: v = ldexpf((float)((int32_t)u % 1000), (int)(r() % 120u) - 60); break;
            default: v = (float)((int32_t)u % 2000) / 999.0f; break;
            }
            memcpy(mem + pm - BASE + 4u * i, &v, 4);
        }
        if (kind == 5) memcpy(mem + pm - BASE + 16, mem + pm - BASE, 16);
        g_esp = BASE + SIZE - 0x100u - (r() & 0xF0u);
        MEM32(g_esp) = 0x12345678u;
        MEM32(g_esp + 4) = pout; MEM32(g_esp + 8) = pdet; MEM32(g_esp + 12) = pm;
        g_eax = r();
