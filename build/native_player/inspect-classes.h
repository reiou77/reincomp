// Temporary: dump classes whose name or fields match REINCOMP_INSPECT_CLASSES words.
#include <fstream>
static void inspectClasses(){
    char words[512]{};
    GetEnvironmentVariableA("REINCOMP_INSPECT_CLASSES",words,sizeof words);
    std::vector<std::string> want;
    for(char *w=std::strtok(words,",");w;w=std::strtok(nullptr,","))want.push_back(w);
    auto has=[&](const std::string &s){for(auto &w:want)if(s.find(w)!=s.npos)return true;return false;};
    std::ofstream out("class-dump.txt",std::ios::trunc);
    size_t assemblies=0;
    auto all=static_cast<P *>(il2cpp_domain_get_assemblies(il2cpp_domain_get(),&assemblies));
    for(size_t a=0;a<assemblies;++a){
        auto image=il2cpp_assembly_get_image(all[a]);
        for(size_t i=0,n=il2cpp_image_get_class_count(image);i<n;++i){
            auto klass=il2cpp_image_get_class(image,i);
            if(!klass)continue;
            std::string cname=il2cpp_class_get_name(klass);
            auto top=klass;
            while(auto d=il2cpp_class_get_declaring_type(top)){cname=std::string(il2cpp_class_get_name(d))+"/"+cname;top=d;}
            std::string q=std::string(il2cpp_class_get_namespace(top))+"."+cname;
            bool match=has(q);
            P it=nullptr;
            if(!match)while(auto f=il2cpp_class_get_fields(klass,&it))if(has(il2cpp_field_get_name(f))){match=true;break;}
            if(!match)continue;
            auto parent=il2cpp_class_get_parent(klass);
            out<<"class "<<q<<" : "<<(parent?il2cpp_class_get_name(parent):"-")<<"  ["<<il2cpp_image_get_name(image)<<"]\n";
            it=nullptr;
            while(auto f=il2cpp_class_get_fields(klass,&it)){
                auto tn=il2cpp_type_get_name(il2cpp_field_get_type(f));
                out<<"  field 0x"<<std::hex<<il2cpp_field_get_offset(f)<<std::dec<<" "<<(tn?tn:"?")<<" "<<il2cpp_field_get_name(f)<<"\n";
            }
            it=nullptr;
            while(auto m=il2cpp_class_get_methods(klass,&it)){
                out<<"  method "<<il2cpp_method_get_name(m)<<"(";
                for(uint32_t p=0,c=il2cpp_method_get_param_count(m);p<c;++p){
                    auto tn=il2cpp_type_get_name(il2cpp_method_get_param(m,p));
                    out<<(p?", ":"")<<(tn?tn:"?")<<" "<<il2cpp_method_get_param_name(m,p);
                }
                out<<")\n";
            }
        }
    }
    out.close();
    ExitProcess(0);
}
