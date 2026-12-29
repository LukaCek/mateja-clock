#pragma once
#include "ImmichConfig.h"
#include <mbedtls/sha256.h>
#include <mbedtls/platform_util.h>
#include <cstring>
#include <cstdio>
#include <initializer_list>
namespace immichdestination {
inline void digest(const immichconfig::Config& c,char (&out)[65]){
  mbedtls_sha256_context sha;mbedtls_sha256_init(&sha);mbedtls_sha256_starts_ret(&sha,0);
  for(const char* v:{c.baseUrl,c.apiKey,c.album,c.albumId})mbedtls_sha256_update_ret(&sha,reinterpret_cast<const uint8_t*>(v),strlen(v)+1);
  const uint8_t trust=c.publicRoots;mbedtls_sha256_update_ret(&sha,&trust,1);uint8_t h[32];mbedtls_sha256_finish_ret(&sha,h);mbedtls_sha256_free(&sha);for(unsigned i=0;i<32;i++)snprintf(out+i*2,3,"%02x",h[i]);mbedtls_platform_zeroize(h,sizeof(h));
}
}
