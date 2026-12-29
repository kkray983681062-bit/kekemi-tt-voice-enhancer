/* Compile this translation unit alone. Exercises the generic path even if
   the installed file also has a historical fingerprint. The SDK stays inert. */
#include "../../src/audio/sdk_audio.c"
#include <stdio.h>
#include <stdlib.h>
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr,"fail %d: %s\n",__LINE__,#x); return 1; } } while (0)
int wmain(int argc, wchar_t **argv) {
    REQUIRE(argc>=2);
    for (int i=1;i<argc;++i) {
        TTSDKAudio a={0}, expected={0};
        REQUIRE(tt_sdk_audio_file(argv[i],&expected) && expected.channels && expected.quality);
        FILE *fp=_wfopen(argv[i],L"rb");
        REQUIRE(fp && !fseek(fp,0,SEEK_END));
        long n=ftell(fp);
        REQUIRE(n>0 && n<=128*1024*1024 && !fseek(fp,0,SEEK_SET));
        BYTE *data=malloc((size_t)n);
        REQUIRE(data && fread(data,1,n,fp)==(size_t)n);
        fclose(fp);
        AudioImage image={.raw=data,.length=(DWORD)n};
        REQUIRE(inspect_audio_image(&image,&a) && a.channels && a.quality);
        /* Deliberately incomplete private copies only. No edits to installed files. */
        DWORD q=(DWORD)a.rate.quality_rva, h=(DWORD)a.stereo.mode_write_rva;
        BYTE *rate=data+(section_data(&image,image.text,q,1)-image.raw);
        BYTE *ch=data+(section_data(&image,image.text,h,1)-image.raw);
        *rate^=1;
        REQUIRE(inspect_audio_image(&image,&a) && a.channels && !a.quality);
        *ch^=1;
        REQUIRE(!inspect_audio_image(&image,&a) && !a.channels && !a.quality);
        *rate^=1;
        REQUIRE(inspect_audio_image(&image,&a) && a.quality && !a.channels);
        *ch^=1;
        AudioTables tables={0};
        audio_tables(&image,&tables);
        tables.hits[DEVICE]=2;
        REQUIRE(!channel_contract(&image,&tables,&a.stereo));
        tables.hits[STREAM]=2;
        REQUIRE(!quality_contract(&image,&tables,&a.rate));
        AudioImage short_image={.raw=data,.length=1024};
        REQUIRE(!inspect_audio_image(&short_image,&a));
        free(data);
        printf("PASS SDK %d: generic recognition, independent rejection, ambiguous and truncated cases\n",i);
    }
    return 0;
}
