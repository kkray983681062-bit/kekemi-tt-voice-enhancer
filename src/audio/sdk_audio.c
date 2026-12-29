#define WIN32_LEAN_AND_MEAN
#include "sdk_audio.h"
#include <string.h>
#include <wchar.h>

/* TT's two Windows editions use the same x64 ZEGO audio contract. The PE
   function lengths in the exception directory describe that contract without
   depending on a particular SDK build ID, load address or file hash. Only the
   named ZEGO audio exports and audio tables below are accepted. */
typedef struct {
    const BYTE *raw;
    DWORD length, size;
    ULONGLONG preferred;
    const IMAGE_SECTION_HEADER *text, *data, *ro;
    const RUNTIME_FUNCTION *methods;
    DWORD count;
    const IMAGE_EXPORT_DIRECTORY *exports;
    IMAGE_DATA_DIRECTORY export_dir;
} AudioImage;

static DWORD read32(const void *p) { DWORD v; memcpy(&v,p,sizeof v); return v; }
static ULONGLONG read64(const void *p) { ULONGLONG v; memcpy(&v,p,sizeof v); return v; }

static const BYTE *section_data(const AudioImage *s, const IMAGE_SECTION_HEADER *part,
                                DWORD rva, DWORD n) {
    if (!part || rva < part->VirtualAddress) return NULL;
    DWORD delta = rva - part->VirtualAddress;
    if (delta > part->SizeOfRawData || n > part->SizeOfRawData - delta ||
        delta > part->Misc.VirtualSize || n > part->Misc.VirtualSize - delta) return NULL;
    return s->raw + part->PointerToRawData + delta;
}

static BOOL image_metadata(AudioImage *s, TTSDKAudio *out) {
    if (s->length < sizeof(IMAGE_DOS_HEADER)+sizeof(IMAGE_NT_HEADERS64)) return FALSE;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)s->raw;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < (LONG)sizeof(*dos) ||
        (DWORD)dos->e_lfanew > s->length - sizeof(IMAGE_NT_HEADERS64) || dos->e_lfanew % 4) return FALSE;
    const IMAGE_NT_HEADERS64 *pe = (const IMAGE_NT_HEADERS64 *)(s->raw + dos->e_lfanew);
    const IMAGE_OPTIONAL_HEADER64 *opt = &pe->OptionalHeader;
    DWORD n = pe->FileHeader.NumberOfSections;
    if (pe->Signature != IMAGE_NT_SIGNATURE || pe->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        !(pe->FileHeader.Characteristics & IMAGE_FILE_DLL) || opt->Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        pe->FileHeader.SizeOfOptionalHeader != sizeof(*opt) || opt->NumberOfRvaAndSizes < 4 ||
        !n || n > 32 || n * sizeof(IMAGE_SECTION_HEADER) > s->length - dos->e_lfanew - sizeof(*pe) ||
        opt->SizeOfImage > 128u*1024u*1024u || opt->SizeOfImage < 1024u*1024u) return FALSE;
    s->size=opt->SizeOfImage;
    s->preferred=opt->ImageBase;
    const IMAGE_SECTION_HEADER *sec=(const IMAGE_SECTION_HEADER *)(pe+1), *pdata=NULL;
    DWORD end=0;
    for (DWORD i=0; i<n; ++i) {
        const IMAGE_SECTION_HEADER *h=&sec[i];
        if (h->VirtualAddress < end || h->VirtualAddress >= s->size ||
            h->Misc.VirtualSize > s->size - h->VirtualAddress ||
            h->PointerToRawData > s->length || h->SizeOfRawData > s->length - h->PointerToRawData)
            return FALSE;
        end=h->VirtualAddress + h->Misc.VirtualSize;
        if (!memcmp(h->Name,".text\0\0",8)) s->text=h;
        else if (!memcmp(h->Name,".rdata\0",8)) s->ro=h;
        else if (!memcmp(h->Name,".data\0\0",8)) s->data=h;
        else if (!memcmp(h->Name,".pdata\0",8)) pdata=h;
    }
    if (!s->text || !s->ro || !s->data || !pdata ||
        !(s->text->Characteristics & IMAGE_SCN_MEM_EXECUTE) ||
        (s->text->Characteristics & IMAGE_SCN_MEM_WRITE) ||
        (s->ro->Characteristics & (IMAGE_SCN_MEM_WRITE|IMAGE_SCN_MEM_EXECUTE)) ||
        !(s->data->Characteristics & IMAGE_SCN_MEM_WRITE) ||
        s->data->Misc.VirtualSize < s->data->SizeOfRawData + 0x1400 ||
        s->ro->Misc.VirtualSize < 256 || s->ro->SizeOfRawData < 256) return FALSE;
    IMAGE_DATA_DIRECTORY pd=opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (pd.Size%sizeof(RUNTIME_FUNCTION) || pd.Size%4 || pd.VirtualAddress%4) return FALSE;
    s->methods=(const RUNTIME_FUNCTION *)section_data(s,pdata,pd.VirtualAddress,pd.Size);
    s->count=pd.Size/sizeof(RUNTIME_FUNCTION);
    if (!s->methods || !s->count || s->count>300000) return FALSE;
    for (DWORD i=0; i<s->count; ++i) {
        const RUNTIME_FUNCTION *m=&s->methods[i];
        if (m->BeginAddress >= m->EndAddress ||
            (i && m->BeginAddress <= s->methods[i-1].BeginAddress) ||
            !section_data(s,s->text,m->BeginAddress,m->EndAddress-m->BeginAddress)) return FALSE;
    }
    s->export_dir=opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    s->exports=(const IMAGE_EXPORT_DIRECTORY *)section_data(s,s->ro,s->export_dir.VirtualAddress,
                                                             sizeof(IMAGE_EXPORT_DIRECTORY));
    if (!s->exports || s->exports->NumberOfFunctions>4096 || s->exports->NumberOfNames>4096) return FALSE;
    const char *name=(const char *)section_data(s,s->ro,s->exports->Name,sizeof("ZegoExpressEngine.dll"));
    if (!name || memcmp(name,"ZegoExpressEngine.dll",sizeof("ZegoExpressEngine.dll"))) return FALSE;
    out->image_size=s->size;
    out->header=dos->e_lfanew;
    out->timestamp=pe->FileHeader.TimeDateStamp;
    return TRUE;
}

static DWORD audio_export(const AudioImage *s, const char *name) {
    const IMAGE_EXPORT_DIRECTORY *d=s->exports;
    const BYTE *names=section_data(s,s->ro,d->AddressOfNames,d->NumberOfNames*4);
    const BYTE *ords=section_data(s,s->ro,d->AddressOfNameOrdinals,d->NumberOfNames*2);
    const BYTE *funcs=section_data(s,s->ro,d->AddressOfFunctions,d->NumberOfFunctions*4);
    if (!names || !ords || !funcs) return 0;
    DWORD bytes=(DWORD)strlen(name)+1;
    for (DWORD i=0; i<d->NumberOfNames; ++i) {
        const BYTE *str=section_data(s,s->ro,read32(names+i*4),bytes);
        if (!str || memcmp(str,name,bytes)) continue;
        WORD ord; memcpy(&ord,ords+i*2,sizeof ord);
        if (ord>=d->NumberOfFunctions) return 0;
        DWORD code=read32(funcs+ord*4);
        return section_data(s,s->text,code,16) ? code : 0;
    }
    return 0;
}

static DWORD method_size(const AudioImage *s, DWORD start) {
    DWORD lo=0,hi=s->count;
    while (lo<hi) {
        DWORD i=lo+(hi-lo)/2;
        const RUNTIME_FUNCTION *m=&s->methods[i];
        if (m->BeginAddress==start) return m->EndAddress-start;
        if (m->BeginAddress<start) lo=i+1; else hi=i;
    }
    return 0;
}

static DWORD method_at(const AudioImage *s, DWORD table, unsigned slot) {
    const BYTE *p=section_data(s,s->ro,table+8*slot,8);
    if (!p) return 0;
    ULONGLONG offset=read64(p)-s->preferred;
    return offset < s->size && section_data(s,s->text,(DWORD)offset,1) ? (DWORD)offset : 0;
}

enum { NATIVE, PUBLISHER, STREAM, DEVICE, ENGINE, ENCODER, TABLE_COUNT };
typedef struct { DWORD pos[TABLE_COUNT], hits[TABLE_COUNT]; } AudioTables;
static void audio_tables(const AudioImage *s, AudioTables *t) {
    /* Zero denotes a leaf with no unwind entry. -1 is a nonessential slot. */
    static const short shape[TABLE_COUNT][11]={
        {47,147,112,0,0,65,0,139,0,2328,40},
        {256,189,320,219,0,328,0,0,0,349,102},
        {157,336,34,0,0,72,134,1030,0,0,0},
        {40,104,53,217,170,-1,0,128,106,0,153},
        {52,0,56,0,0,218,791,392,75,0,115},
        {52,49,0,0,0,0,0,80,0,0,0}
    };
    DWORD size=min(s->ro->Misc.VirtualSize,s->ro->SizeOfRawData);
    for (DWORD off=0;off<=size-11*8;off+=8) {
        DWORD pos=s->ro->VirtualAddress+off, first=method_at(s,pos,0);
        if (!first) continue;
        DWORD length=method_size(s,first);
        for (unsigned k=0;k<TABLE_COUNT;++k) {
            if (length!=(DWORD)shape[k][0]) continue;
            BOOL matches=TRUE;
            for (unsigned j=1;j<11;++j) {
                DWORD f=method_at(s,pos,j);
                if (!f || (shape[k][j]>=0 && method_size(s,f)!=(DWORD)shape[k][j])) { matches=FALSE; break; }
            }
            if (matches) { ++t->hits[k]; t->pos[k]=pos; }
        }
    }
}

/* The two state objects in the compatible SDKs each have a single, simple
   getter. Check the data boundary AND the destination of the accessor. */
static BOOL state_accessor(const AudioImage *s, DWORD state) {
    const BYTE *text=s->raw+s->text->PointerToRawData;
    DWORD size=min(s->text->SizeOfRawData,s->text->Misc.VirtualSize);
    unsigned hits=0;
    for (DWORD i=0;i+8<=size;i+=16) {
        if (text[i]!=0x48 || text[i+1]!=0x8b || text[i+2]!=0x05 || text[i+7]!=0xc3) continue;
        int64_t dest=(int64_t)s->text->VirtualAddress+i+7+(int32_t)read32(text+i+3);
        if (dest==state) ++hits;
    }
    return hits==1;
}

static BOOL quality_contract(const AudioImage *s, const AudioTables *t, EngineProfile *q) {
    if (t->hits[NATIVE]!=1 || t->hits[PUBLISHER]!=1 || t->hits[STREAM]!=1 ||
        t->pos[PUBLISHER]+0x710!=t->pos[STREAM]) return FALSE;
    DWORD accessor=method_at(s,t->pos[STREAM],19);
    if (method_size(s,accessor)!=1296 || accessor<0x1260) return FALSE;
    DWORD quality=accessor+385, init=quality-0x1260;
    const BYTE *r=section_data(s,s->text,quality,8), *c=section_data(s,s->text,init,7);
    static const BYTE read_kbps[]={0xf2,0x0f,0x10,0x83,0x00,0x0c,0x00,0x00};
    if (!r || !c || memcmp(r,read_kbps,8) || memcmp(c,"\x48\x8d\x05",3) ||
        (int64_t)init+7+(int32_t)read32(c+3)!=t->pos[STREAM]) return FALSE;
    DWORD state=s->data->VirtualAddress+s->data->SizeOfRawData+0x13d8;
    if (!state_accessor(s,state)) return FALSE;
    q->layout=(TTLayout){state,t->pos[NATIVE],t->pos[PUBLISHER],t->pos[STREAM],TT_LAYOUT_MODERN64};
    q->constructor_rva=init; memcpy(q->constructor,c,7);
    q->quality_rva=quality; memcpy(q->quality,r,8);
    return TRUE;
}

static BOOL channel_contract(const AudioImage *s, const AudioTables *t, TTChannelLayout *l) {
    if (t->hits[DEVICE]!=1 || t->hits[ENGINE]!=1 || t->hits[ENCODER]!=1) return FALSE;
    DWORD capture=audio_export(s,"zego_express_set_audio_capture_stereo_mode");
    if (!capture || method_size(s,capture)!=200) return FALSE;
    const BYTE *entry=section_data(s,s->text,capture,12);
    if (!entry || memcmp(entry,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48",12)) return FALSE;
    DWORD dev=t->pos[DEVICE], mode=method_at(s,dev,105);
    const BYTE *setter=section_data(s,s->text,mode+47,6);
    if (method_size(s,mode)!=147 || !setter || memcmp(setter,"\x89\x9f\x84\x07\0\0",6)) return FALSE;
    /* These independent audio device methods must all refer to the same
       session member. Never guess it from a previous installation. */
    static const struct { WORD slot, bytes, offset; BYTE operand; } refs[]={
        {1,104,56,0x8f},{3,217,91,0x8e},{7,128,73,0x87},{8,106,60,0x87},
        {17,100,54,0x83},{18,161,108,0x86},{19,106,60,0x87},{20,789,588,0x87}
    };
    DWORD sessions=0;
    for (size_t i=0;i<sizeof(refs)/sizeof(refs[0]);++i) {
        DWORD m=method_at(s,dev,refs[i].slot);
        const BYTE *p=section_data(s,s->text,m+refs[i].offset,7);
        if (method_size(s,m)!=refs[i].bytes || !p || p[0]!=0x48 || p[1]!=0x8b ||
            p[2]!=refs[i].operand) return FALSE;
        DWORD field=read32(p+3);
        if ((field&7) || field<0x210000 || field>=0x240000 || (i && field!=sessions)) return FALSE;
        sessions=field;
    }
    DWORD encoder=0;
    for (DWORD i=0;i<s->count;++i) {
        const RUNTIME_FUNCTION *m=&s->methods[i];
        if (m->EndAddress-m->BeginAddress!=156) continue;
        const BYTE *p=section_data(s,s->text,m->BeginAddress+126,6);
        if (p && !memcmp(p,"\x89\xb3\x44\x01\0\0",6)) {
            if (encoder) return FALSE;
            encoder=m->BeginAddress+126;
        }
    }
    DWORD root=s->data->VirtualAddress+s->data->SizeOfRawData+0xb80;
    if (!encoder || !state_accessor(s,root)) return FALSE;
    *l=(TTChannelLayout){{0},s->size,capture,mode+47,encoder,root,dev,t->pos[ENGINE],t->pos[ENCODER],sessions};
    return TRUE;
}

static BOOL inspect_audio_image(AudioImage *s, TTSDKAudio *out) {
    if (!image_metadata(s,out) || !audio_export(s,"zego_express_get_version") ||
        !audio_export(s,"zego_express_get_audio_config_by_channel") ||
        !audio_export(s,"zego_express_set_audio_config_by_channel")) return FALSE;
    AudioTables t={0};
    audio_tables(s,&t);
    out->quality=quality_contract(s,&t,&out->rate);
    out->channels=channel_contract(s,&t,&out->stereo);
    return out->quality || out->channels;
}

BOOL tt_sdk_audio_file(const wchar_t *path, TTSDKAudio *out) {
    if (!out) return FALSE;
    memset(out,0,sizeof(*out));
    if (!path) return FALSE;
    const wchar_t *name=wcsrchr(path,L'\\');
    if (_wcsicmp(name?name+1:path,L"ZegoExpressEngine.dll")) return FALSE;
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return FALSE;
    LARGE_INTEGER n;
    BOOL ok=FALSE;
    if (GetFileSizeEx(f,&n) && n.QuadPart>=1024*1024 && n.QuadPart<=128*1024*1024) {
        HANDLE map=CreateFileMappingW(f,NULL,PAGE_READONLY,0,0,NULL);
        if (map) {
            AudioImage image={0};
            image.raw=(const BYTE *)MapViewOfFile(map,FILE_MAP_READ,0,0,0);
            image.length=n.LowPart;
            if (image.raw) {
                ok=inspect_audio_image(&image,out);
                UnmapViewOfFile(image.raw);
            }
            CloseHandle(map);
        }
    }
    CloseHandle(f);
    return ok;
}
