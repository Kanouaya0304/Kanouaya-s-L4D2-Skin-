static unsigned low_count;
static void SDK_THISCALL low_mock(void *self,const char *name,float gain,int pitch,int flags,float time) {
    CHECK(self==plugin.sound && !strcmp(name,sounds[SOUND_LOW_AMMO_LAST]));
    CHECK(gain==1 && pitch==100 && !flags && time==0);
    low_count++;
}

static void test_log_limit(void) {
    wchar_t tmp[MAX_PATH],old[MAX_PATH+8];
    CHECK(GetTempPathW(MAX_PATH,tmp) && GetTempFileNameW(tmp,L"fl8",0,plugin_log_path()));
    CHECK(swprintf(old,MAX_PATH+8,L"%ls.1",plugin_log_path())>0);
    verbose_log=false;
    TRACE_LOG("not emitted");
    WIN32_FILE_ATTRIBUTE_DATA info;
    CHECK(GetFileAttributesExW(plugin_log_path(),GetFileExInfoStandard,&info) && info.nFileSizeLow==0);
    FILE *f=_wfopen(plugin_log_path(),L"wb");
    CHECK(f && !fseek(f,512*1024-1,SEEK_SET) && fputc('a',f)=='a' && !fclose(f));
    verbose_log=true;
    TRACE_LOG("debug enabled");
    CHECK(GetFileAttributesExW(old,GetFileExInfoStandard,&info) && info.nFileSizeLow==512*1024);
    CHECK(GetFileAttributesExW(plugin_log_path(),GetFileExInfoStandard,&info) && info.nFileSizeLow>0 && info.nFileSizeLow<100);
    CHECK(DeleteFileW(old) && DeleteFileW(plugin_log_path()));
    *plugin_log_path()=0;
    verbose_log=false;
    puts("PASS silent trace, verbose and 512 KiB live rotation");
}
