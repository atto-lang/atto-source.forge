// Nested in Parser to share its lexer, literal checks and source positions.
// Closed, immutable values only. Fields refer to SSA slots or shared immutable
// products. In particular a zero-field product still has a nominal type.
class StructValues {
  Parser& p;
  using Name = std::string;
  struct Value {
    Name type;
    int slot = -1;
    bool flag = false;
    bool omitted = false;
    std::optional<std::int64_t> payload;
    std::shared_ptr<const std::vector<Value>> fields;
    explicit Value(Name t = "", int i = -1) : type(std::move(t)), slot(i) {}
  };
  struct Cursor { Token token; std::size_t at; };
  struct Formal {
    Name type, name;
    std::optional<Value> fallback, when_none;
    std::optional<Cursor> default_start;
    std::size_t default_end=0;
  };
  using Formals = std::vector<Formal>;
  using Env = std::unordered_map<Name,Value>;
  struct Member {
    Name owner, name, result;
    Formals params;
    Cursor body;
    std::size_t bytes = 0;
  };
  std::unordered_map<Name,Formals> shapes;
  std::vector<Member> members;
  using Family=std::vector<const Member*>;
  std::unordered_map<Name,std::unordered_map<Name,Family>> families;
  // Member storage is fixed before the first body is checked. Track the
  // selected specialization, so overloads can delegate to one another.
  std::unordered_set<const Member*> active;
  Program ir;
  unsigned work = 0;
  std::size_t replay_bytes = 0;
  unsigned depth = 0;
  bool checking = false;

  Cursor mark() const { return {p.tok_,p.at_}; }
  void restore(Cursor c) { p.tok_=c.token; p.at_=c.at; }
  bool at(std::string_view t) const { return p.tok_.text==t; }
  bool take(std::string_view t) { return p.take(t); }
  void need(std::string_view t) { if (!take(t)) p.error("E_SYNTAX: unexpected token"); }
  void charge() {
    if (++work>65536) p.error("E_SOURCE_LIMIT: struct expansion");
  }
  Name id() {
    auto n=p.aggregate_identifier();
    if (n=="constructor" || n=="mtd" || n=="with" || n=="None" || n=="Some" || n=="omit" || n=="_") p.error("E_SYNTAX: reserved name");
    return n;
  }
  std::unordered_map<Name,Name> substitutions;
  std::unordered_set<Name> generic_owners;

  Name specialize(Name base) {
    if (!generic_owners.contains(base)) return base;
    need("<");
    Name arg;
    if (take("int")) arg="int";
    else if (take("bool")) arg="bool";
    else p.error("E_TYPE: expected scalar type argument");
    need(">");
    return base+"<"+arg+">";
  }
  Name type() {
    if (auto it=substitutions.find(Name(p.tok_.text));it!=substitutions.end()) {
      p.next(); return it->second;
    }
    if (generic_owners.contains(Name(p.tok_.text))) return specialize(p.identifier());
    if (take("int")) return "int";
    if (take("bool")) return "bool";
    // Pair is a contextual builtin in aggregate expressions.
    if (take("Pair")) return "Pair";
    return id();
  }
  static std::size_t find(const Formals& fields, const Name& name) {
    for (std::size_t i=0;i<fields.size();++i)
      if (fields[i].name==name) return i;
    return fields.size();
  }
  static bool scalar(const Name& t) { return t=="int" || t=="bool"; }
  void require(const Value& v,const Name& t) {
    if (v.type!=t) p.error("E_TYPE: incompatible struct value");
  }
  Value emit(Instruction ins) {
    charge();
    if (checking) return Value("int");
    ir.instructions.push_back(ins);
    return Value("int",int(ir.instructions.size()-1));
  }
  Value literal() {
    if (at("true") || at("false")) {
      Value v("bool"); v.flag=at("true"); p.next(); return v;
    }
    return emit({Op::Constant,p.aggregate_integer()});
  }
  static bool option(const Name& type) { return type=="int?" || type=="bool?"; }
  Value option_literal(const Name& expected="",bool bare=false) {
    if (take("None")) return Value(expected.empty()?"None":expected);
    bool wrapped=take("Some");
    if (wrapped) need("(");
    else if (!bare) p.error("E_TYPE: expected Option literal");
    Value v;
    if (at("true") || at("false")) {
      v.type="bool?"; v.payload=at("true"); p.next();
    } else {
      v.type="int?"; v.payload=p.aggregate_integer();
    }
    if (wrapped) need(")");
    if (!expected.empty()) require(v,expected);
    return v;
  }
  bool punct(std::string_view word) {
    if (p.source_.substr(p.tok_.offset,word.size())!=word) return false;
    for (char c:word) need(std::string_view(&c,1));
    return true;
  }
  Formal field(const Formals& prior,bool formal=false,Name label={}) {
    if (prior.size()>=32) p.error("E_SOURCE_LIMIT: too many slots");
    Name t;
    if (formal && take("Option")) {
      need("<"); t=type(); need(">");
      if (!scalar(t)) p.error("E_TYPE: expected scalar Option");
      t+="?";
    } else {
      t=type();
      if (formal && scalar(t) && p.source_.substr(p.tok_.offset,3)!="?" "?=" && take("?")) t+="?";
    }
    Formal f{t,label.empty()?id():label,{},{},{},0};
    if (find(prior,f.name)!=prior.size()) p.error("E_DUPLICATE: duplicate slot");
    return f;
  }
  void member(Name owner) {
    if (members.size()>=128) p.error("E_SOURCE_LIMIT: too many members");
    const bool ctor=take("constructor");
    if (!ctor) need("mtd");
    if (owner.empty()) {
      need("on"); owner=type();
      if (ctor) take("with");
    }
    Name name=ctor ? "" : id();
    std::vector<Name> vars;
    if (!ctor && take("<")) {
      do {
        auto v=id();
        if (vars.size()>=2 || substitutions.contains(v) || shapes.contains(v) ||
            std::find(vars.begin(),vars.end(),v)!=vars.end())
          p.error("E_TYPE: invalid generic parameter");
        vars.push_back(v);
      } while (take(","));
      need(">");
    }
    // Enumerate at most four concrete signatures. Intersections with any
    // previously registered vector are duplicate declarations, even unused.
    auto start=mark();
    for (unsigned mask=0;mask<(1u<<vars.size());++mask) {
      restore(start);
      for (std::size_t i=0;i<vars.size();++i)
        substitutions[vars[i]]=(mask&(1u<<i))?"bool":"int";
      signature(owner,name,vars);
      for (const auto& v:vars) substitutions.erase(v);
    }
  }
  void signature(const Name& owner,const Name& name,const std::vector<Name>& vars,bool owner_header=false) {
    if (members.size()>=128) p.error("E_SOURCE_LIMIT: too many specializations");
    Formals params;
    std::unordered_set<Name> inferred;
    need("(");
    if (!take(")")) {
      do {
        // Probe the label delimiter before committing to a type spelling.
        Name label;
        bool optional=false;
        if (p.tok_.kind==Kind::Word) {
          auto saved=mark();
          p.next(); take("?");
          bool first=at(":");
          restore(saved);
          if (first) { label=id(); optional=take("?"); need(":"); }
        }
        inferred.emplace(p.tok_.text);
        auto f=field(params,true,label);
        if (label.empty())
          optional=at("?") && p.source_.substr(p.tok_.offset,2)!="?=" &&
                   p.source_.substr(p.tok_.offset,2)!="??" && take("?");
        if (option(f.type) && p.source_.substr(p.tok_.offset,3)!="?" "?=" &&
            (punct("?=") || punct("??")))
          f.when_none=option_literal(f.type,true);
        if (optional) {
          if (punct("?" "?=")) {
            if (option(f.type)) f.fallback=option_literal(f.type,true);
            else {
              if (!scalar(f.type)) p.error("E_TYPE: scalar default required");
              Env prior;
              for (const auto& arg:params) prior.emplace(arg.name,Value(arg.type));
              f.default_start=mark();
              bool previous=checking;
              checking=true;
              require(expr(prior,false),f.type);
              checking=previous;
              f.default_end=p.tok_.offset;
            }
          } else if (option(f.type)) f.fallback=Value(f.type);
          else p.error("E_TYPE: missing scalar omission default");
        }
        params.push_back(std::move(f));
      } while (take(","));
      need(")");
    }
    for (auto& v:vars)
      if (!inferred.contains(v)) p.error("E_TYPE: uninferable type parameter");
    Name result;
    if (!name.empty()) {
      need(":"); result=type();
      if (!scalar(result)) p.error("E_TYPE: expected scalar return");
    }
    if (owner_header) { need(":"); need("self"); }
    for (const auto& m:members) {
      if (m.owner!=owner || m.name!=name || m.params.size()!=params.size()) continue;
      if (std::equal(params.begin(),params.end(),m.params.begin(),
            [](const Formal& a,const Formal& b){return a.type==b.type;}))
        p.error("E_DUPLICATE: duplicate struct signature");
    }
    members.push_back({owner,name,result,std::move(params),mark()});
    // Resolve attachments after all owners are known, even for unused bodies.
    need("{");
    unsigned level=1;
    while (level) {
      if (p.tok_.kind==Kind::End) p.error("E_SYNTAX: unterminated member");
      if (at("{")) ++level;
      if (at("}")) --level;
      p.next();
    }
    members.back().bytes=p.at_-members.back().body.token.offset;
  }
  void declaration() {
    take("pub");
    if (!take("struct")) { member(""); return; }
    Name owner;
    if (take("Box")) {
      if (!at("<")) p.error("E_TYPE: Box requires explicit specialization");
      owner="Box";
    } else owner=type();
    if (take("<")) {
      auto var=id(); need(">");
      if (scalar(owner) || shapes.contains(owner) || var==owner ||
          shapes.contains(var) || !generic_owners.insert(owner).second)
        p.error("E_TYPE: invalid generic owner");
      auto start=mark();
      for (Name concrete:{"int","bool"}) {
        restore(start);
        substitutions[var]=concrete;
        shape(owner+"<"+concrete+">");
      }
      substitutions.erase(var);
    } else shape(owner);
  }
  void shape(const Name& owner) {
    if (scalar(owner) || shapes.size()>=32) p.error("E_TYPE: invalid owner");
    if (shapes.contains(owner)) p.error("E_DUPLICATE: duplicate owner");
    const bool keyword=take("as");
    if (!keyword) need("{");
    Formals fields;
    while (!at(keyword?"end":"}")) {
      const auto last_field=p.tok_.offset;
      auto f=field(fields);
      if (!scalar(f.type) && !shapes.contains(f.type)) p.error("E_TYPE: unknown field type");
      fields.push_back(std::move(f));
      if (!take(";") && !at(keyword?"end":"}") &&
          p.source_.substr(last_field,p.tok_.offset-last_field).find_first_of("\r\n")==Name::npos)
        p.error("E_SYNTAX: expected field separator");
    }
    shapes.emplace(owner,std::move(fields));
    p.next(false,true);
    if (take("with")) {
      need("{");
      while (!take("}")) { take("pub"); member(owner); }
    }
  }
  Value product(const Name& owner,std::vector<Value> fields) {
    const auto& layout=shapes.at(owner);
    if (fields.size()!=layout.size()) p.error("E_ARITY: field count");
    for (std::size_t i=0;i<fields.size();++i) require(fields[i],layout[i].type);
    Value v(owner);
    v.fields=std::make_shared<const std::vector<Value>>(std::move(fields));
    return v;
  }
  Value assignments(const Name& owner,const Env& env) {
    const auto& layout=shapes.at(owner);
    std::vector<Value> slots(layout.size());
    while (!at("}")) {
      need("self"); need(".");
      auto i=find(layout,id());
      if (i==slots.size()) p.error("E_TYPE: unknown field");
      if (!slots[i].type.empty()) p.error("E_STRUCT_INIT: repeated field");
      need("="); slots[i]=expr(env,false); require(slots[i],layout[i].type);
      if (!take(";") && !at("}")) p.error("E_SYNTAX: expected semicolon");
    }
    for (const auto& v:slots)
      if (v.type.empty()) p.error("E_STRUCT_INIT: missing field");
    return product(owner,std::move(slots));
  }
  Value body(const Member& m,Env env,const Value& receiver) {
    if (!active.insert(&m).second) p.error("E_STRUCT_INIT: constructor delegation cycle");
    if (active.size()>32) p.error("E_SOURCE_LIMIT: constructor delegation depth");
    replay_bytes+=m.bytes;
    if (replay_bytes>8*1024*1024) p.error("E_SOURCE_LIMIT: struct body replay");
    auto resume=mark();
    restore(m.body);
    need("{");
    Value result;
    if (!m.name.empty()) {
      env.emplace("self",receiver);
      need("return"); result=expr(env,false); require(result,m.result); need(";");
    } else if (take("constructor")) {
      // Forward checked parameter values. A delegating body cannot write
      // fields or observe the still-uninitialized receiver.
      result=call(env,receiver,"",false);
      need(";");
    } else if (take("if")) {
      need("(");
      auto cond=expr(env,false);
      if (take("is")) { need("omitted"); cond.flag=cond.omitted; }
      else if (punct("==")) {
        if (!option(cond.type)) p.error("E_TYPE: expected Option comparison");
        cond.flag=cond.payload==option_literal(cond.type).payload;
      } else require(cond,"bool");
      need(")");
      const bool validate=checking;
      checking=validate || !cond.flag;
      need("{"); auto yes=assignments(m.owner,env); need("}");
      checking=validate || cond.flag;
      need("else"); need("{"); auto no=assignments(m.owner,env); need("}");
      checking=validate;
      result=cond.flag ? yes : no;
    } else result=assignments(m.owner,env);
    need("}"); restore(resume);
    active.erase(&m);
    return result;
  }
  struct Argument { Name label; Value value; };
  Value resolve(const Value& receiver,const Name& name,const std::vector<Argument>& args) {
    auto owner=families.find(receiver.type);
    if (owner==families.end() || !owner->second.contains(name)) p.error("E_TYPE: unknown member");
    const auto& group=owner->second.at(name);
    for (std::size_t i=0;i<group.size();++i) charge();
    // A named argument must denote the same slot across all declarations
    // containing that slot. A shorter overload may lack it entirely.
    std::vector<std::size_t> slots;
    for (const auto& arg:args) {
      auto index=slots.size();
      if (!arg.label.empty()) {
        index=32;
        for (auto m:group) {
          auto i=find(m->params,arg.label);
          if (i<m->params.size()) { index=i; break; }
        }
        if (index==32) p.error("E_ARGUMENT_LABEL: unknown label");
        for (auto m:group)
          if (index<m->params.size() && m->params[index].name!=arg.label)
            p.error("E_ARGUMENT_LABEL: inconsistent labels");
      }
      if (std::find(slots.begin(),slots.end(),index)!=slots.end())
        p.error("E_DUPLICATE: repeated argument");
      slots.push_back(index);
    }
    const Member* best=nullptr;
    bool tied=false, mismatch=false, exact=false;
    for (auto m:group) {
      const auto& params=m->params;
      bool bound[32]={};
      bool legal=true, typed=true;
      for (std::size_t i=0;i<slots.size();++i) {
        auto j=slots[i];
        if (j>=params.size()) { legal=false; break; }
        const auto& t=args[i].value.type;
        if (t=="<hole>") continue;
        bound[j]=true;
        if (params[j].type!=t && !(t=="None" && option(params[j].type))) typed=false;
      }
      for (std::size_t i=0;i<params.size();++i)
        if (!bound[i] && !params[i].fallback && !params[i].default_start) legal=false;
      if (!legal) continue;
      if (!typed) { mismatch=true; continue; }
      bool full=std::all_of(bound,bound+params.size(),[](bool b){return b;});
      if (!best || (full && !exact)) { best=m; exact=full; tied=false; }
      else if (full==exact) tied=true;
    }
    if (!best) p.error(mismatch?"E_TYPE: argument type":"E_ARITY: unbound parameter");
    if (tied) p.error("E_AMBIGUOUS: ambiguous overload");
    Env env;
    for (std::size_t i=0;i<slots.size();++i) {
      const auto& f=best->params[slots[i]];
      auto v=args[i].value;
      if (v.type=="<hole>") continue;
      if (v.type=="None") v=f.when_none.value_or(Value(f.type));
      v.omitted=false;
      env.emplace(f.name,std::move(v));
    }
    for (const auto& f:best->params) {
      if (env.contains(f.name)) continue;
      Value v;
      if (f.default_start) {
        auto saved=mark();
        replay_bytes+=f.default_end-f.default_start->token.offset;
        if (replay_bytes>8*1024*1024) p.error("E_SOURCE_LIMIT: struct default replay");
        restore(*f.default_start);
        v=expr(env,false);
        require(v,f.type);
        if (p.tok_.offset!=f.default_end) p.error("E_SYNTAX: invalid default");
        restore(saved);
      } else v=f.fallback.value();
      v.omitted=true;
      env.emplace(f.name,std::move(v));
    }
    return body(*best,std::move(env),receiver);
  }
  Value call(const Env& env,const Value& receiver,const Name& name,bool main=true) {
    need("(");
    std::vector<Argument> args;
    bool named=false;
    if (!take(")")) {
      do {
        if (args.size()>=32) p.error("E_ARITY: too many arguments");
        Name label;
        if (p.tok_.kind==Kind::Word) {
          auto saved=mark();
          auto word=p.tok_.text;
          p.next();
          if (take("=") || (at(":") && p.source_.substr(p.tok_.offset,2)!="::" && take(":"))) {
            label=word; named=true;
          } else restore(saved);
        }
        if (named && label.empty()) p.error("E_SYNTAX: positional after named");
        Value v;
        if (take("omit") || take("_")) v.type="<hole>";
        else if (at("Some") || at("None")) v=option_literal();
        else v=expr(env,main);
        args.push_back({label,std::move(v)});
      } while (take(","));
      need(")");
    }
    return resolve(receiver,name,args);
  }
  Value atom(const Env& env,bool main) {
    charge();
    if (p.tok_.kind==Kind::Number || at("-") || at("true") || at("false")) return literal();
    if (take("(")) { auto v=expr(env,main); need(")"); return v; }
    auto name=p.identifier();
    if (main) name=specialize(name);
    if (main && shapes.contains(name)) {
      if (p.source_.substr(p.tok_.offset,2)!="::") p.error("E_SYNTAX: expected ::make");
      need(":"); need(":"); need("make");
      if (!take("{")) return call(env,Value(name),"");
      std::vector<Value> values;
      if (!take("}")) {
        do {
          if (values.size()>=32) p.error("E_ARITY: too many fields");
          values.push_back(expr(env,true));
        } while (take(","));
        need("}");
      }
      return product(name,std::move(values));
    }
    auto it=env.find(name);
    if (it==env.end() && name=="self") p.error("E_STRUCT_INIT: self unavailable during construction");
    if (it==env.end()) p.error("E_TYPE: unknown binding");
    Value v=it->second;
    if (!take(".")) return v;
    if (!shapes.contains(v.type)) p.error("E_TYPE: expected product receiver");
    auto member=id();
    if (main && at("(")) return call(env,v,member);
    const auto& layout=shapes.at(v.type);
    auto i=find(layout,member);
    if (i==layout.size()) p.error("E_TYPE: unknown field");
    if (checking) return Value(layout[i].type);
    return v.fields->at(i);
  }
  Value expr(const Env& env,bool main,int priority=0) {
    if (++depth>48) p.error("E_SOURCE_LIMIT: struct expression depth");
    Value v=atom(env,main);
    for (;;) {
      int prec=at("*")?2:(at("+") || at("-"))?1:0;
      if (prec<=priority) break;
      auto op=at("*")?Op::Mul:at("+")?Op::Add:Op::Sub;
      p.next();
      Value rhs=expr(env,main,prec);
      require(v,"int"); require(rhs,"int");
      v=emit({op,0,v.slot,rhs.slot});
    }
    --depth;
    return v;
  }
 public:
  explicit StructValues(Parser& parser):p(parser) {}
  Program parse() {
    while (at("define") || at("constructor")) {
      if (take("define")) declaration();
      else {
        need("constructor"); need("("); auto owner=type(); need(")");
        signature(owner,"",{},true);
      }
    }
    // No further insertions can invalidate pointers after declaration collection.
    for (const auto& m:members) families[m.owner][m.name].push_back(&m);
    checking=true;
    for (const auto& m:members) {
      if (!shapes.contains(m.owner)) p.error("E_TYPE: unknown member owner");
      const auto& layout=shapes.at(m.owner);
      if (find(layout,m.name)!=layout.size()) p.error("E_DUPLICATE: method shadows field");
      Env params;
      for (const auto& f:m.params) {
        if (!scalar(f.type) && !option(f.type) && !shapes.contains(f.type)) p.error("E_TYPE: unknown parameter type");
        params.emplace(f.name,Value(f.type));
      }
      body(m,std::move(params),Value(m.owner));
    }
    checking=false;
    take("pub"); need("fnc"); need("main"); need("("); need(")"); need(":"); need("int"); need("{");
    Env locals;
    while (take("const")) {
      auto owner=type(), local=id();
      if (!shapes.contains(owner)) p.error("E_TYPE: unknown local type");
      if (generic_owners.contains(local)) p.error("E_DUPLICATE: local shadows generic owner");
      if (shapes.contains(local) || locals.contains(local)) p.error("E_DUPLICATE: local binding");
      need("="); auto value=expr(locals,true); require(value,owner); need(";");
      locals.emplace(local,std::move(value));
    }
    need("return"); auto value=expr(locals,true); require(value,"int"); need(";"); need("}");
    if (p.tok_.kind!=Kind::End) p.error("E_SYNTAX: trailing source");
    emit({Op::Return,0,value.slot});
    verify(ir);
    return std::move(ir);
  }
};
