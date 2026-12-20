    if(active_asset->codec!=1){
     /* NATIVE VHEV00002 (patch_suite.py 9): HEVC's stream layer, then Videodec2's HEVC entry points (not cached) */
     static int shevc=-2;
     if(shevc==-2){
      shevc=module_by_name("libSceVdecShevc");diag_log("SHEVC libSceVdecShevc handle=%d",shevc);
      if(shevc>=0){void*f=NULL;diag_log("SHEVC sceSdecQueryMemorySwHevc %s",symbol(shevc,"sceSdecQueryMemorySwHevc",&f)?"absent":"present");}
     }
     void*q=NULL,*c=NULL;
     if(!symbol(handle,"sceVideodec2QueryHevcDecoderMemoryInfo",&q) && !symbol(handle,"sceVideodec2CreateHevcDecoder",&c)){
      memcpy(&s->QueryDecoderMemoryInfo,&q,sizeof(q));memcpy(&s->CreateDecoder,&c,sizeof(c));
      diag_log("SHEVC using sceVideodec2QueryHevcDecoderMemoryInfo / sceVideodec2CreateHevcDecoder");
     }else diag_log("SHEVC HEVC entry points absent: the generic ones");
    }
