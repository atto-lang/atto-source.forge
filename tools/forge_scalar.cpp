#include "atto/hosted_serial_actor_v1.hpp"
#include "atto/scalar_emit.hpp"
#include "atto/verified_scalar_frame.hpp"
#include "atto/hosted_static_stdio_v1.hpp"
#include "atto/hosted_expression_stdio_v1.hpp"
#include "atto/list_pattern_guest.hpp"
#include "atto/closed_recursive_source.hpp"
#include "atto/durable_counter_emit.hpp"
#include "atto/durable_scalar_emit.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <string_view>
#include <exception>

namespace fs = std::filesystem;
using atto::forge::scalar::max_source_bytes;
using atto::forge::scalar::emit_cpp_source;
static int deny(const char* msg) { std::cerr << msg << '\n'; return 2; }
static int deny_parse(const atto::forge::scalar::Parsed& parsed) {
  std::cerr << atto::forge::scalar::parse_error_name(parsed.error)
            << " byte=" << parsed.error_offset;
  const auto advice = atto::forge::scalar::parse_error_advice(parsed.error);
  if (!advice.empty()) std::cerr << ": " << advice;
  std::cerr << '\n';
  return 2;
}
static int deny_named_stage(const atto::forge::recursive::Admission& named) {
  if (!named.int_division) return deny("E_NAMED_STAGE_PROFILE");
  std::cerr << "E_INT_DIVISION byte=" << named.offset << ": "
            << atto::forge::int_division_reason << '\n';
  return 2;
}
static void binding_warnings(const atto::forge::scalar::Parsed& parsed) {
  for(const auto offset:parsed.redundant_mut_offsets)
    std::cerr<<"warning[redundant_mut] byte="<<offset<<": 'val' already implies mutable contents\n";
}

// Restricted portable diagnostic profile: never format arbitrary input or host paths.
static bool portable_identifier(std::string_view s) {
  const auto letter=[](char ch){return (ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||ch=='_';};
  if(s.empty()||s.size()>128||!letter(s.front()))return false;
  for(char ch:s)if(!letter(ch)&&!(ch>='0'&&ch<='9'))return false;
  return true;
}
// Validate the complete original byte buffer, including discarded comments.
// Reject non-scalar UTF-8, overlong encodings, raw NUL and a leading BOM.
static bool portable_source_bytes(std::string_view s) {
  if(s.starts_with("\xef\xbb\xbf"))return false;
  for(std::size_t i=0;i<s.size();) {
    const auto first=static_cast<unsigned char>(s[i++]);
    if(first==0)return false;
    if(first<0x80)continue;
    unsigned n=0, cp=0, minimum=0;
    if(first>=0xc2&&first<=0xdf){n=1;cp=first&0x1f;minimum=0x80;}
    else if(first>=0xe0&&first<=0xef){n=2;cp=first&0x0f;minimum=0x800;}
    else if(first>=0xf0&&first<=0xf4){n=3;cp=first&7;minimum=0x10000;}
    else return false;
    if(n>s.size()-i)return false;
    while(n--){
      const auto next=static_cast<unsigned char>(s[i++]);
      if((next&0xc0)!=0x80)return false;
      cp=(cp<<6)|(next&0x3f);
    }
    if(cp<minimum||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
  }
  return true;
}
static int json_failure(const char* code,const char* phase,const char* message) {
  std::cerr<<"{\"schemaVersion\":1,\"code\":\""<<code<<"\",\"severity\":\"error\",\"phase\":\""
           <<phase<<"\",\"message\":\""<<message<<"\",\"subject\":null,\"primary\":null,\"related\":[],\"fixes\":[]}\n";
  return 2;
}
static int json_check(const fs::path& input) {
  const auto unsupported=[](){return json_failure("ATTO-E-CAPABILITY-UNSUPPORTED","capability","Portable diagnostic mapping unavailable in this scalar profile.");};
  const auto io=[](){return json_failure("ATTO-E-IO","io","Source input unavailable.");};
  const auto file_id=input.filename().string();
  if(input.extension()!=".atto"||!portable_identifier(input.stem().string()))return io();
  std::error_code ec;
  if(!fs::is_regular_file(input,ec)||ec)return io();
  const auto size=fs::file_size(input,ec);
  if(ec||size>max_source_bytes)return io();
  std::ifstream file(input,std::ios::binary);
  if(!file)return io();
  std::string source(static_cast<std::size_t>(size),'\0');
  if(!source.empty())file.read(source.data(),static_cast<std::streamsize>(size));
  if(!file||file.peek()!=std::char_traits<char>::eof())return io();
  if(!portable_source_bytes(source))return io();
  // Authenticate the entire closed scalar profile before reporting a name error.
  using atto::forge::scalar::Kind;
  const auto lexed=atto::forge::scalar::tokenize(source);
  if(!lexed.ok()||lexed.tokens.size()!=13)return unsupported();
  const auto& tokens=lexed.tokens;
  const auto word=[&](std::size_t i,std::string_view text){
    return tokens[i].kind==Kind::name && std::string_view(source).substr(tokens[i].offset,tokens[i].length)==text;
  };
  if(!word(0,"pub")||!word(1,"fnc")||!word(2,"main")||
     tokens[3].kind!=Kind::lparen||tokens[4].kind!=Kind::rparen||
     tokens[5].kind!=Kind::colon||!word(6,"int")||tokens[7].kind!=Kind::lbrace||
     !word(8,"return")||(tokens[9].kind!=Kind::name&&tokens[9].kind!=Kind::integer)||
     tokens[10].kind!=Kind::semicolon||tokens[11].kind!=Kind::rbrace||tokens[12].kind!=Kind::end)
    return unsupported();
  const auto parsed=atto::forge::scalar::parse_source(source);
  if(parsed.ok()){
    if(!atto::forge::scalar::validate_ast(parsed))return json_failure("ATTO-E-INTERNAL","internal","Scalar AST validation failed.");
    return 0;
  }
  const auto start=parsed.error_offset,len=parsed.unresolved_identifier_length;
  if(parsed.error!=atto::forge::scalar::ParseError::unbound_local||len==0||start>source.size()||len>source.size()-start)return unsupported();
  const auto subject=std::string_view(source).substr(start,len);
  if(tokens[9].kind!=Kind::name||tokens[9].offset!=start||tokens[9].length!=len||!portable_identifier(subject))return unsupported();
  // Only restricted ASCII identifiers and basename are serialized; no raw exception strings.
  std::cerr<<"{\"schemaVersion\":1,\"code\":\"ATTO-E-NAME-UNRESOLVED\",\"severity\":\"error\",\"phase\":\"resolve\",\"message\":\"Cannot resolve name '"
           <<subject<<"'.\",\"subject\":\""<<subject<<"\",\"primary\":{\"file\":\""<<file_id
           <<"\",\"startByte\":"<<start<<",\"endByte\":"<<start+len<<"},\"related\":[],\"fixes\":[]}\n";
  return std::cerr ? 1 : 2;
}

int main(int argc, char** argv) {
  if(argc>=2&&std::string_view(argv[1])=="--diagnostic-format=jsonl"){
    if(argc!=4||std::string_view(argv[2])!="--check")
      return json_failure("ATTO-E-CAPABILITY-UNSUPPORTED","capability","Only scalar check mode supports this diagnostic profile.");
    try{return json_check(fs::path(argv[3]));}
    catch(const std::exception&){return json_failure("ATTO-E-INTERNAL","internal","Compiler check failed.");}
  }

  // Side-effect-free bounded source admission for editors and CI.
  const bool list_check = argc == 4 && std::string(argv[1]) == "--check" && std::string(argv[2]) == "--list-pattern-v1";
  if ((argc == 3 && std::string(argv[1]) == "--check") || list_check) {
    const fs::path input(argv[list_check ? 3 : 2]);
    if (input.extension() != ".atto")
      return deny("E_PATH: expected .atto input");
    std::error_code check_error;
    if (!fs::is_regular_file(input, check_error) || check_error)
      return deny("E_SOURCE: not a regular input file");
    const auto size = fs::file_size(input, check_error);
    if (check_error || size > max_source_bytes)
      return deny("E_SOURCE_LIMIT");
    std::ifstream file(input, std::ios::binary);
    if (!file) return deny("E_SOURCE: read failed");
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!text.empty()) file.read(text.data(), static_cast<std::streamsize>(size));
    if (!file || file.peek() != std::char_traits<char>::eof())
      return deny("E_SOURCE: changing or truncated input");
    if (list_check) {
      const auto list=atto::forge::list_guest::compile(text);
      if(!list.ok()) {
        std::cerr << atto::forge::list_guest::error_name(list.candidate ? list.error : atto::forge::list_guest::Error::unsupported) << " byte=" << list.offset << '\n';
        return 2;
      }
      return 0;
    }
    const auto named=atto::forge::recursive::admit(text);
    if(named.selected){
      if(!named.stage||!atto::forge::recursive::emit_pipeline(named.stage->upstream,named.stage->stages,named.stage->bindings))
        return deny_named_stage(named);
      return 0;
    }
    const auto parsed = atto::forge::scalar::parse_source(text);
    binding_warnings(parsed);
    if (!parsed.ok()) return deny_parse(parsed);
    if (!atto::forge::scalar::validate_ast(parsed))
      return deny("E_AST: scalar AST rejected");
    return 0;
  }
  const bool disable_frame = argc == 5 && std::string(argv[1]) == "--no-verified-frame-v1";
  const bool verified_frame = argc == 5 && std::string(argv[1]) == "--verified-frame-v1";
  const bool hosted_actor = argc == 5 && std::string(argv[1]) == "--hosted-serial-actor-v1";
  const bool strict = argc == 5 && std::string(argv[1]) == "--verify=strict";
  const bool scalar_codec = argc == 5 && std::string(argv[1]) == "--durable-scalar-codec-v1";
  const bool durable = scalar_codec || (argc == 5 && std::string(argv[1]) == "--durable-counter-actor-v1");
  const bool list_profile = argc == 5 && std::string(argv[1]) == "--list-pattern-v1";
  const bool hosted_stdio = argc == 5 && std::string(argv[1]) == "--hosted-static-stdio-v1";
  const bool expression_stdio = argc == 5 && std::string(argv[1]) == "--hosted-expression-stdio-v1";
  const int offset = (hosted_actor || strict || verified_frame || disable_frame || durable || list_profile || hosted_stdio || expression_stdio) ? 1 : 0;
  if (argc != 4 + offset || std::string(argv[2+offset]) != "-o")
    return deny("E_USAGE: forge_scalar [--hosted-serial-actor-v1|--verified-frame-v1|--no-verified-frame-v1|--verify=strict|--durable-counter-actor-v1|--durable-scalar-codec-v1|--list-pattern-v1|--hosted-static-stdio-v1|--hosted-expression-stdio-v1] input.atto -o output.cpp");
  const fs::path input(argv[1+offset]), output(argv[3+offset]);
  if (input.extension() != ".atto" || output.extension() != ".cpp")
    return deny("E_PATH: expected .atto and .cpp");
  std::error_code ec;
  if (!fs::is_regular_file(input, ec) || ec)
    return deny("E_SOURCE: not a regular input file");
  ec.clear();
  const auto in_absolute = fs::absolute(input, ec);
  if (ec) return deny("E_PATH: invalid input");
  ec.clear();
  const auto out_absolute = fs::absolute(output, ec);
  if (ec || in_absolute.lexically_normal() == out_absolute.lexically_normal())
    return deny("E_PATH: source/output alias");
  // Disallow symlinked ancestor directories as well as symlink basenames.
  // This is a fail-closed preflight, not a replacement for OS-level sandboxing
  // or atomic directory-descriptor-relative file operations.
  fs::path candidate_parent = out_absolute.lexically_normal().root_path();
  for (const auto& part : out_absolute.lexically_normal().relative_path().parent_path()) {
    candidate_parent /= part;
    ec.clear();
    const auto status = fs::symlink_status(candidate_parent, ec);
    if (ec || fs::is_symlink(status) || !fs::is_directory(status))
      return deny("E_PATH: unsafe output parent");
  }
  ec.clear();
  if (fs::exists(output, ec)) {
    if (ec) return deny("E_PATH: invalid output");
    ec.clear();
    if (fs::equivalent(input, output, ec) && !ec)
      return deny("E_PATH: hard-link alias");
  }
  // is_symlink(path, ec) may set ENOENT for a new destination.
  // Only classify an existing path as a symlink; new outputs are valid.
  // exists(path) follows links: dangling links report false and must still
  // be rejected. symlink_status examines the directory entry itself.
  auto unsafe_target = [](const fs::path& path, bool temporary) {
    std::error_code err;
    const auto status = fs::symlink_status(path, err);
    if (err == std::errc::no_such_file_or_directory) return false;
    if (err) return true;
    if (fs::is_symlink(status)) return true;
    if (!fs::exists(status)) return false;
    // Never truncate or overwrite a pre-existing temporary artifact.
    if (temporary) return true;
    return !fs::is_regular_file(status);
  };
  if (unsafe_target(output, false))
    return deny("E_PATH: output symlink or unsafe file");
  const fs::path temporary = output.string() + ".part";
  if (unsafe_target(temporary, true))
    return deny("E_PATH: temporary path already exists or is unsafe");
  ec.clear();
  const auto size = fs::file_size(input, ec);
  if (ec || size > max_source_bytes) {
    return deny("E_SOURCE_LIMIT");
  }
  std::ifstream file(input, std::ios::binary);
  if (!file) return deny("E_SOURCE: read failed");
  std::string source(static_cast<std::size_t>(size), '\0');
  if (!source.empty()) file.read(source.data(), static_cast<std::streamsize>(size));
  if (!file || file.peek() != std::char_traits<char>::eof()) {
    return deny("E_SOURCE: changing or truncated input");
  }
  std::optional<std::string> generated;
  if (expression_stdio) {
    try {
      generated = atto::forge::hosted_expression::compile(source);
    } catch (const atto::forge::hosted_expression::Rejected& error) {
      std::cerr << error.code << " byte=" << error.offset << '\n';
      return 2;
    }
  } else if (hosted_stdio) {
    generated = atto::forge::hosted_stdio::compile(source);
    if (!generated) return deny("E_HOSTED_STDIO_PROFILE");
  } else if (list_profile) {
    auto list=atto::forge::list_guest::compile(source);
    if(!list.ok()) {
      std::cerr << atto::forge::list_guest::error_name(list.candidate ? list.error : atto::forge::list_guest::Error::unsupported) << " byte=" << list.offset << '\n';
      return 2;
    }
    generated=std::move(list.source);
  } else if (durable) {
    try {
      generated=scalar_codec?std::optional<std::string>(atto::forge::scalar::emit_durable_scalar_v1_cpp(source)):atto::forge::scalar::emit_durable_counter_v1(source);
    } catch(const atto::forge::scalar::durable_state_sealed& sealed) {
      ec.clear(); fs::remove(output, ec);
      return deny(sealed.what());
    } catch(const std::invalid_argument&) {
      ec.clear(); fs::remove(output, ec);
      return deny("E_DURABLE_SCALAR_SCHEMA_V1");
    }
    if (!generated) {
      ec.clear(); fs::remove(output, ec);
      return deny("E_DURABLE_COUNTER_ACTOR_ABI");
    }
  } else if (verified_frame) {
    const auto parsed=atto::forge::scalar::parse_source(source);
    binding_warnings(parsed);
    generated=atto::forge::scalar::emit_verified_frame(parsed);
    if(!generated)return deny("E_VERIFIED_FRAME_PROFILE");
  } else if (hosted_actor) {
    try {
      generated = atto::forge::hosted_serial_actor::compile(source);
    } catch (const atto::forge::hosted_serial_actor::Rejection& e) {
      std::cerr << e.diagnostic << " byte=" << e.offset << '\n';
      return 2;
    }
  } else {
    const auto named=atto::forge::recursive::admit(source);
    if(named.selected){
      if(strict||!named.stage)return deny_named_stage(named);
      generated=atto::forge::recursive::emit_pipeline(named.stage->upstream,named.stage->stages,named.stage->bindings);
      if(!generated)return deny("E_NAMED_STAGE_PROFILE");
    }else{
    const auto parsed = strict ? atto::forge::scalar::parse_verified_strict_i64(source) : atto::forge::scalar::parse_source(source);
    binding_warnings(parsed);
    if (!parsed.ok()) return deny_parse(parsed);
    if (!strict && !disable_frame && parsed.leading_scalar_closure)
      generated = atto::forge::scalar::emit_verified_frame(parsed);
    if (!generated) generated = atto::forge::scalar::emit_cpp(parsed);
    if (!generated) {
      return deny("E_AST: scalar AST rejected before code emission");
    }
    }
  }
  std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
  if (!out) return deny("E_OUTPUT: open failed");
  out.write(generated->data(), static_cast<std::streamsize>(generated->size()));
  out.flush();
  const bool written = static_cast<bool>(out);
  out.close();
  if (!written || !out) {
    ec.clear(); fs::remove(temporary, ec);
    return deny("E_OUTPUT: incomplete write");
  }
  ec.clear();
  fs::rename(temporary, output, ec);
  if (ec) {
    ec.clear(); fs::remove(temporary, ec);
    return deny("E_OUTPUT: publication failed");
  }
  return 0;
}
