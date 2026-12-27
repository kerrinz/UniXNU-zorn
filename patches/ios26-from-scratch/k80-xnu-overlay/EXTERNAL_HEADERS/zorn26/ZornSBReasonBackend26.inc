// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(ARM64_BOARD_CONFIG_ZORN)
static ZornSBReason26 zornSBReason26;
int zorn26_sb_reason_begin(uint64_t id){return zorn26_sb_claim(id,&zornSBReason26.state);}
static int zorn26_sb_reason_contains(const uint8_t *p,uint32_t n,const char *word){
    uint32_t m=0;while(word[m])++m;if(m>n)return 0;
    for(uint32_t i=0;i<=n-m;++i){uint32_t j=0;while(j<m){uint8_t c=p[i+j];if(c>='A'&&c<='Z')c+='a'-'A';if(c!=(uint8_t)word[j])break;++j;}if(j==m)return 1;}return 0;
}
static int zorn26_sb_reason_hex(uint8_t c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
void zorn26_sb_reason_finish(uint32_t status,uint32_t items,const uint8_t *p,uint32_t n){
    if(__atomic_load_n(&zornSBReason26.state,__ATOMIC_RELAXED)!=1)return;
    ZornSBReason26 out={0};out.state=2;out.status=status;out.items=items;
    if(status==8){
        if(!p || n>511){out.status=6;}
        else {
            out.sourceBytes=n;
            const char *deny[]={"thread state","register state","register dump","stack trace","backtrace:","binary images:","thread 0 crashed","thread 1 crashed","exception codes:"};
            for(unsigned i=0;i<sizeof(deny)/sizeof(deny[0]);++i)if(zorn26_sb_reason_contains(p,n,deny[i]))out.status=9;
            if(out.status==8)for(uint32_t i=0;i<n;){
                if(i+2<n&&p[i]=='0'&&(p[i+1]=='x'||p[i+1]=='X')&&zorn26_sb_reason_hex(p[i+2])){
                    static const uint8_t replacement[]="<hex>";uint32_t end=i+3;while(end<n&&zorn26_sb_reason_hex(p[end]))++end;
                    if(out.length+5>191){out.clipped=1;break;}for(unsigned j=0;j<5;++j)out.text[out.length++]=replacement[j];++out.redactions;i=end;
                }else{if(out.length==191){out.clipped=1;break;}uint8_t c=p[i++];if(c=='\n'||c=='\r'||c=='\t'){c=' ';++out.sanitized;}else if(c<32||c>=127){c='?';++out.sanitized;}out.text[out.length++]=c;}
            }
        }
    }
    // Single claimant owns payload until release publication;no pointers saved.
    zornSBReason26.status=out.status;zornSBReason26.items=out.items;zornSBReason26.sourceBytes=out.sourceBytes;zornSBReason26.length=out.length;zornSBReason26.redactions=out.redactions;zornSBReason26.clipped=out.clipped;zornSBReason26.sanitized=out.sanitized;for(uint32_t i=0;i<out.length;++i)zornSBReason26.text[i]=out.text[i];
    __atomic_store_n(&zornSBReason26.state,2u,__ATOMIC_RELEASE);
}
void zorn26_sb_reason_snapshot(ZornSBReason26 *out){
    *out=(ZornSBReason26){0};out->state=__atomic_load_n(&zornSBReason26.state,__ATOMIC_ACQUIRE);if(out->state!=2)return;
    out->status=zornSBReason26.status;out->items=zornSBReason26.items;out->sourceBytes=zornSBReason26.sourceBytes;out->length=zornSBReason26.length;out->redactions=zornSBReason26.redactions;out->clipped=zornSBReason26.clipped;out->sanitized=zornSBReason26.sanitized;for(uint32_t i=0;i<out->length;++i)out->text[i]=zornSBReason26.text[i];
}
#endif
