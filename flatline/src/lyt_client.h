// Included by plugin_main.c. Read the game's existing replicated EMS text only.
// No new event registrations, network traffic, hooks or guessed engine offsets.
// sdk/dt_recv.h: RecvPropArray emits the element template followed by the
// array property. Before the engine links m_pArrayProp the template is still
// present. Only use an exact [0] sibling in the same validated rules table.
static const RecvProp *lyt_template(const RecvTable *table, const RecvProp *array)
{
    if (array->m_pArrayProp) return array->m_pArrayProp;
    if (!valid_table(table)) return NULL;
    for (int i = 1; i < table->m_nProps; ++i) {
        if (&table->m_pProps[i] != array) continue;
        const RecvProp *prev = &table->m_pProps[i-1];
        if (prev->m_pVarName && !strcmp(prev->m_pVarName, "m_szScriptedHUDStringSet[0]"))
            return prev;
        break;
    }
    return NULL;
}

static bool lyt_offsets(const RecvProp *data)
{
    unsigned remaining = 512;
    int base = -1;
    const RecvProp *array = find_prop(data->m_pDataTable, "m_szScriptedHUDStringSet",
                                      0, MAX_TABLE_DEPTH, &remaining, &base);
    if (!array || base < 0) return false;
    enum { LYT_DPT_STRING = 4 };
    const int slots = (int)(sizeof(lyt.offset) / sizeof(lyt.offset[0]));
    const int width = (int)sizeof(((LytHud *)0)->slot[0]);
    const char *layout;
    if (array->m_RecvType == SDK_DPT_ARRAY) {
        const RecvProp *elem = lyt_template(data->m_pDataTable, array);
        if (!memory_access(elem, sizeof(*elem), false)) {
            log_line("LYT_LAYOUT missing template count=%d stride=%d", array->m_nElements, array->m_ElementStride);
            return false;
        }
        const int stride = array->m_ElementStride;
        const int start = base ? base : elem->m_Offset;
        if (array->m_nElements < slots || stride < width || stride > 1024 ||
            elem->m_RecvType != LYT_DPT_STRING || elem->m_StringBufferSize < width ||
            elem->m_StringBufferSize > stride || elem->m_Offset < 0 ||
            elem->m_Offset > MAX_NETVAR_OFFSET || start <= 0 ||
            start > MAX_NETVAR_OFFSET - width - (slots-1)*stride) {
            log_line("LYT_LAYOUT invalid template type=%d size=%d offset=%d base=%d count=%d stride=%d",
                     elem->m_RecvType, elem->m_StringBufferSize, elem->m_Offset, base, array->m_nElements, stride);
            return false;
        }
        layout = array->m_pArrayProp ? "linked" : "sibling";
        for (int i = 0; i < slots; ++i) lyt.offset[i] = start + i*stride;
    } else if (array->m_RecvType == SDK_DPT_DATATABLE && valid_table(array->m_pDataTable) &&
               array->m_pDataTable->m_nProps >= slots) {
        layout = "table";
        for (int i = 0; i < slots; ++i) {
            const RecvProp *elem = &array->m_pDataTable->m_pProps[i];
            if (elem->m_RecvType != LYT_DPT_STRING || elem->m_StringBufferSize < width ||
                elem->m_Offset < 0 || elem->m_Offset > MAX_NETVAR_OFFSET-base-width) return false;
            const int offset = base + elem->m_Offset;
            if (offset <= 0 || (i && offset < lyt.offset[i-1]+width)) return false;
            lyt.offset[i] = offset;
        }
    } else return false;
    log_line("LYT EMS layout ready first=%d stride=%d source=%s", lyt.offset[0],
             lyt.offset[1]-lyt.offset[0], layout);
    return true;
}

static void lyt_bind(const ClientClass *classes)
{
    memset(&lyt, 0, sizeof(lyt));
    for (unsigned i = 0; i < MAX_CLASS_LIST && memory_access(classes, sizeof(*classes), false);
         ++i, classes = classes->m_pNext) {
        const RecvTable *table = classes->m_pRecvTable;
        if (!valid_table(table) || strcmp(table->m_pNetTableName, "DT_TerrorGameRulesProxy")) continue;
        for (int j = 0; j < table->m_nProps; ++j) {
            const RecvProp *prop = &table->m_pProps[j];
            if (prop->m_RecvType != SDK_DPT_DATATABLE || !prop->m_pVarName ||
                strcmp(prop->m_pVarName, "terror_gamerules_data") || prop->m_Offset != 0 ||
                !executable_address((const void *)prop->m_DataTableProxyFn)) continue;
            lyt.cls = classes;
            if (lyt_offsets(prop)) lyt.data = prop;
            else lyt.deferred = prop;
            return;
        }
        log_line("LYT EMS layout unsupported; native only");
        return;
    }
}

static bool lyt_read(LytHud *hud)
{
    PtrOfInt network = METHOD(PtrOfInt, plugin.entities, ENTS_GetClientNetworkable);
    if (!network || lyt.passes >= 2) return false;
    // Resolve a live game rules proxy incrementally. Never retain the entity across frames.
    for (int step = 0; step < 32; ++step) {
        int index = lyt.index ? lyt.index : ++lyt.cursor;
        if (index > 2047) {
            lyt.cursor = 0;
            lyt.next += 3000;
            if (++lyt.passes == 2) log_line("LYT HUD proxy unavailable; native only this round");
            return false;
        }
        void *net = network(plugin.entities, index);
        typedef const ClientClass *(SDK_THISCALL *GetClass)(void *);
        GetClass get = METHOD(GetClass, net, NETWORKABLE_GetClientClass);
        if (!get || get(net) != lyt.cls) {
            if (lyt.index) {
                lyt.cursor = 0;
                lyt.passes = 0;
            }
            lyt.index = 0;
            continue;
        }
        lyt.index = index;
        void *proxy = base_entity(entity_at(index)), *rules = NULL;
        if (!proxy) return false;
        lyt.data->m_DataTableProxyFn(lyt.data, &rules, proxy, index);
        if (!rules || rules == proxy || !memory_access(rules, (size_t)lyt.offset[14]+128, false)) {
            if (!lyt.warned) log_line("LYT HUD rules unavailable");
            lyt.warned = true;
            lyt.next += 500;
            return false;
        }
        for (unsigned i = 1; i <= 14; ++i) {
            if (i > 4 && i < 8) continue;
            const char *src = (const char *)rules + lyt.offset[i];
            size_t n = strnlen(src, 128);
            if (n >= 128) {
                if (!lyt.warned) log_line("LYT HUD invalid text slot=%u", i);
                lyt.warned = true;
                return false;
            }
            memcpy(hud->slot[i], src, n+1);
        }
        if (!lyt.read_ok) {
            log_line("LYT HUD slots readable");
            lyt.read_ok = true;
        }
        return true;
    }
    return false;
}
