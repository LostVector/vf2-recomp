#pragma once

// Apply the live stock-menu value after ALSA has opened and prepared PCM.
static void restore_stock_pcm_gain(){
    const char *gain=std::getenv("ACM_STOCK_GAIN");
    if(!gain||!*gain)return;
    snd_ctl_t *ctl=nullptr;
    const int opened=snd_ctl_open(&ctl,"hw:1",0);
    if(opened<0){
        std::fprintf(stderr,"ACM_PCM_GAIN open=%s\n",snd_strerror(opened));
        return;
    }
    snd_ctl_elem_id_t *id;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_value_t *value;
    snd_ctl_elem_id_alloca(&id);
    snd_ctl_elem_info_alloca(&info);
    snd_ctl_elem_value_alloca(&value);
    snd_ctl_elem_id_set_interface(id,SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_id_set_name(id,"Lineout volume control");
    snd_ctl_elem_info_set_id(info,id);
    snd_ctl_elem_value_set_id(value,id);
    int rc=snd_ctl_elem_info(ctl,info);
    if(rc>=0)rc=snd_ctl_elem_read(ctl,value);
    const unsigned count=rc>=0?snd_ctl_elem_info_get_count(info):0;
    bool valid=count&&snd_ctl_elem_info_get_type(info)==SND_CTL_ELEM_TYPE_INTEGER;
    const char *next=gain;
    bool changed=false;
    for(unsigned i=0;i<count&&valid;++i){
        char *end=nullptr;
        long expected=std::strtol(next,&end,10);
        valid=end!=next&&*end==(i+1==count?'\0':',')&&
            expected>=snd_ctl_elem_info_get_min(info)&&expected<=snd_ctl_elem_info_get_max(info);
        if(!valid)break;
        const long before=snd_ctl_elem_value_get_integer(value,i);
        std::fprintf(stderr,"ACM_PCM_GAIN post-open channel=%u live=%ld expected=%ld\n",i,before,expected);
        changed|=before!=expected;
        snd_ctl_elem_value_set_integer(value,i,expected);
        if(*end)next=end+1;
    }
    if(valid&&changed)rc=snd_ctl_elem_write(ctl,value);
    if(valid&&rc>=0)rc=snd_ctl_elem_read(ctl,value);
    for(unsigned i=0;i<count&&valid&&rc>=0;++i)
        std::fprintf(stderr,"ACM_PCM_GAIN readback channel=%u value=%ld\n",i,snd_ctl_elem_value_get_integer(value,i));
    if(!valid||rc<0)std::fprintf(stderr,"ACM_PCM_GAIN failed expected=%s rc=%d\n",gain,rc);
    snd_ctl_close(ctl);
}
