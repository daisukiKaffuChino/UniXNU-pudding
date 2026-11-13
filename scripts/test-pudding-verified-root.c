/* Host only: real RSA signatures and unchanged original verifier. */
#ifdef NDEBUG
#error "Host verification tests require active assertions"
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <openssl/sha.h>
#include <openssl/rsa.h>
#include <openssl/objects.h>
#include "pudding_verified_root.h"
static uint8_t image[16384], prefix[544], key[395], envelope[640], scratch[8192];
static RSA *rsa;
static int fail_read, fail_hash, fail_stream;
static unsigned reads;
static int hash(const void *p,size_t n,uint8_t out[32]) { return !fail_hash && SHA256(p,n,out)!=NULL; }
static int verify(const uint8_t *k,const uint8_t *d,const uint8_t *s) {
 RSA *r=RSA_new(); BIGNUM *n=BN_bin2bn(k+8,384,NULL), *e=BN_bin2bn(k+392,3,NULL);
 assert(r && n && e && RSA_set0_key(r,n,e,NULL));
 int ok=RSA_verify(NID_sha256,d,32,s,384,r); RSA_free(r); return ok;
}
static int read_blocks(void *ctx,uint64_t b,uint32_t n,uint8_t *out) {
 (void)ctx; ++reads; assert(n<=2 && b<4 && n<=4-b);
 if(fail_read) return 0; memcpy(out,image+b*4096,n*4096); return 1;
}
static int begin(void *ctx) {return !fail_stream && SHA256_Init(ctx);}
static int update(void *ctx,const void *p,size_t n) {return !fail_stream && SHA256_Update(ctx,p,n);}
static int end(void *ctx,uint8_t *d) {return !fail_stream && SHA256_Final(d,ctx);}
static void put(uint8_t *p,uint64_t v,unsigned n) {for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static void sign_prefix(void) {uint8_t d[32];unsigned n=384;SHA256(prefix,160,d);assert(RSA_sign(NID_sha256,d,32,prefix+160,&n,rsa)&&n==384);}
static void fixture(void) {
 memset(prefix,0,sizeof prefix);memcpy(prefix,"VROOT01",7);put(prefix+8,1,4);put(prefix+12,160,4);put(prefix+16,4096,4);
 put(prefix+24,8704,8);put(prefix+32,3,8);put(prefix+152,1,8);prefix[40]=0xaa;
 for(unsigned i=0;i<sizeof image;i++)image[i]=(uint8_t)(i*31+i/97);
 SHA256(image+4096,8704,prefix+56);
 uint8_t table[96];for(unsigned i=0;i<3;i++)SHA256(image+4096+i*4096,i==2?512:4096,table+i*32);
 SHA256(table,sizeof table,prefix+88);SHA256(key,sizeof key,prefix+120);sign_prefix();
}
int main(void) {
 BIGNUM *exp=BN_new();rsa=RSA_new();assert(exp&&rsa&&BN_set_word(exp,65537)&&RSA_generate_key_ex(rsa,3072,exp,NULL));BN_free(exp);
 const BIGNUM *mod,*pub;RSA_get0_key(rsa,&mod,&pub,NULL);memcpy(key,"VROOTKEY",8);assert(BN_bn2binpad(mod,key+8,384)==384);assert(BN_bn2binpad(pub,key+392,3)==3);
 SHA256_CTX ctx;struct pv_io io={&ctx,read_blocks,begin,update,end};struct vr_crypto crypto={hash,verify};struct vr_view v;
 struct pv_geometry g={4096,8704,512}; fixture();
#define BUILD() pv_rebuild(&g,sizeof image,prefix,key,envelope,sizeof envelope,scratch,sizeof scratch,&io,&crypto,&v)
#define REJECT() do {assert(!BUILD());assert(v.hashes==NULL && v.generation==0);}while(0)
 assert(BUILD());assert(reads==2);assert(v.block_count==3&&v.image_bytes==8704);
 assert(pv_verify_range(&g,&v,1,3,image+4096,&crypto));assert(!pv_verify_range(&g,&v,0,1,image,&crypto));assert(!pv_verify_range(&g,&v,3,2,image,&crypto));
 image[4096]^=1;assert(!pv_verify_range(&g,&v,1,1,image+4096,&crypto));REJECT();fixture();
 /* Padding in the final physical block is deliberately not signed. */
 image[4096+8704]^=1;assert(BUILD());
 prefix[160]^=1;REJECT();fixture();prefix[56]^=1;sign_prefix();REJECT();fixture();
 prefix[88]^=1;sign_prefix();REJECT();fixture();prefix[40]^=1;REJECT();fixture();
 put(prefix+152,2,8);sign_prefix();reads=0;REJECT();assert(!reads);fixture();
 key[9]^=1;REJECT();key[9]^=1;fail_read=1;REJECT();fail_read=0;fail_hash=1;REJECT();fail_hash=0;fail_stream=1;REJECT();fail_stream=0;
 assert(!pv_rebuild(&g,sizeof image,prefix,key,envelope,sizeof envelope-1,scratch,sizeof scratch,&io,&crypto,&v));
 g.raw_base=UINT64_MAX-4095;REJECT();g.raw_base=4097;REJECT();g.raw_base=4096;g.raw_bytes=PV_MAX_IMAGE_BYTES+1;REJECT();g.raw_bytes=8704;
 assert(!pv_geometry_valid(&g,4096+8704));assert(BUILD());
 uint8_t gpt[32768]={0};memcpy(gpt+512,"EFI PART",8);put(gpt+584,2,8);put(gpt+592,1,4);put(gpt+596,128,4);
 const uint8_t type[]={0xef,0x57,0x34,0x7c,0,0,0xaa,0x11,0xaa,0x11,0,0x30,0x65,0x43,0xec,0xac};memcpy(gpt+1024,type,16);
 struct pv_geometry os={1048576,6077580800ULL,17408};uint64_t base,blocks;
 put(gpt+1056,34,8);put(gpt+1064,11870241,8);assert(pv_partition(gpt,sizeof gpt,&os,&base,&blocks));assert(base==1065984&&blocks==1483776);
 put(gpt+584,UINT64_MAX,8);assert(!pv_partition(gpt,sizeof gpt,&os,&base,&blocks));put(gpt+584,2,8);
 put(gpt+1064,33,8);assert(!pv_partition(gpt,sizeof gpt,&os,&base,&blocks));put(gpt+1064,11870241,8);
 put(gpt+592,2,4);memcpy(gpt+1152,gpt+1024,128);assert(!pv_partition(gpt,sizeof gpt,&os,&base,&blocks));
 RSA_free(rsa);puts("PASS: real RSA, whole-image and table auth, partial tail, read mutation, generation, callbacks, bounds, GPT slice");return 0;
}
