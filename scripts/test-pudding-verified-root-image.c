/* Host-only exact reconstruction of the reviewed public manifests from source. */
#define _POSIX_C_SOURCE 200809L
#define main fixture_main
#include "test-pudding-verified-root.c"
#undef main
#include <stdlib.h>
#include <sys/stat.h>
#include "pudding_verified_root_data.h"
struct live { SHA256_CTX sha; FILE *source; uint64_t blocks; };
static int source_read(void *p,uint64_t block,uint32_t count,uint8_t *out) {
 struct live *s=p;if(count>32||block>=PUDDING_VR_SOURCE_BYTES/4096||count>PUDDING_VR_SOURCE_BYTES/4096-block)return 0;
 s->blocks+=count;return fseeko(s->source,(off_t)(block*4096),SEEK_SET)==0 && fread(out,4096,count,s->source)==count;
}
int main(int argc,char **argv) {
 if(argc!=3){fprintf(stderr,"usage: test source.img manifest-directory\n");return 2;}
 struct live live={0};live.source=fopen(argv[1],"rb");assert(live.source);
 struct stat before,after;assert(fstat(fileno(live.source),&before)==0&&before.st_size==PUDDING_VR_SOURCE_BYTES);
 uint8_t *buf=malloc(131072),digest[48];assert(buf);assert(fread(buf,1,4096,live.source)==4096);
 SHA256(buf,4096,digest);assert(!memcmp(digest,pudding_vr_header_sha256,32));
 struct pv_io io={&live,source_read,begin,update,end};struct vr_crypto crypto={hash,verify};
 const uint8_t *prefixes[]={pudding_vr_prefix_0,pudding_vr_prefix_1};
 const uint8_t *expected[]={pudding_vr_envelope_sha384_0,pudding_vr_envelope_sha384_1};const char *names[]={"os","systemos"};
 for(unsigned i=0;i<2;i++) {
  const struct pv_geometry *g=&pudding_vr_geometry[i];size_t bytes=544+((g->raw_bytes+4095)/4096)*32;
  uint8_t *rebuilt=malloc(bytes),*reference=malloc(bytes);assert(rebuilt&&reference);struct vr_view view;
  live.blocks=0;assert(pv_rebuild(g,PUDDING_VR_SOURCE_BYTES,prefixes[i],pudding_vr_key,rebuilt,bytes,buf,131072,&io,&crypto,&view));
  assert(live.blocks==view.block_count);char path[4096];assert(snprintf(path,sizeof path,"%s/%s/manifest.bin",argv[2],names[i])<(int)sizeof path);
  FILE *manifest=fopen(path,"rb");assert(manifest);assert(fread(reference,1,bytes,manifest)==bytes&&fgetc(manifest)==EOF);fclose(manifest);
  assert(!memcmp(rebuilt,reference,bytes));SHA384(rebuilt,bytes,digest);assert(!memcmp(digest,expected[i],48));
  assert(source_read(&live,g->raw_base/4096,8,buf));assert(pv_verify_range(g,&view,g->raw_base/4096,8,buf,&crypto));
  if(i==0){uint64_t base,blocks;assert(pv_partition(buf,32768,g,&base,&blocks));assert(base==1065984&&blocks==1483776);}
  printf("PASS actual %s: %llu signed blocks, exact %zu-byte envelope, image SHA256 + envelope SHA384 + fresh read/GPT\n",names[i],(unsigned long long)view.block_count,bytes);fflush(stdout);free(rebuilt);free(reference);
 }
 assert(fstat(fileno(live.source),&after)==0);assert(before.st_size==after.st_size&&before.st_mtim.tv_sec==after.st_mtim.tv_sec&&before.st_mtim.tv_nsec==after.st_mtim.tv_nsec);fclose(live.source);free(buf);return 0;
}
