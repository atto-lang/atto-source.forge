"""Check semantic diagnostics and real x86-64 execution of typed scalar transitions."""
import subprocess
import sys
import tempfile
from pathlib import Path

template = Path(__file__).with_name("consume.atto").read_text(encoding="utf-8")
cancel = template[:template.index("    const paid")] + """    const cancelled = Order.Cancelled(take! pending, tracking);
    return cancelled.reason;
}
"""
positive = [
    (template,1),
    (template.replace("return shipped.receipt","return shipped.tracking"),2),
    (cancel,2),
    (template.replace("int receipt; int tracking;", "int cart; int receipt; int tracking;")
             .replace("return shipped.receipt","return shipped.cart"),0),
    (template.replace("take! paid","take!\n paid"),1),
]
negative = [
    ("take! pending","rt take pending","USE_TAKE_BANG"),
    ("take! pending","pending","MISSING_TAKE"),
    ("take! pending","take ! pending","TAKE_SYNTAX"),
    ("take! pending","take!pending","TAKE_SYNTAX"),
    ("take! pending","take!= pending","TAKE_SYNTAX"),
    ("take! paid","take! pending","MOVED"),
    ("take! paid","take! absent","UNKNOWN_OWNER"),
    ("shipped.receipt","paid.receipt","MOVED"),
    ("shipped.receipt","shipped.cart","FIELD_ACCESS"),
    ("Order.Paid(","Order.Shipped(","ILLEGAL_EDGE"),
    ("Order.Shipped(","Order.Cancelled(","ILLEGAL_EDGE"),
    ("Order.Pending(","Order.Paid(","INITIAL_ONLY"),
    ("Order.Paid(","Other.Paid(","MACHINE"),
    ("Order.Paid(","Order.Fake(","UNKNOWN_STATE"),
    ("pending, receipt","pending","PAYLOAD_ARITY"),
    ("pending, receipt","pending, cart, receipt","PAYLOAD_ARITY"),
    ("pending, receipt","pending, pending","PAYLOAD_TYPE"),
    ("int cart;","Cart cart;","FIELD_TYPE"),
    ("const paid","const pending","DUPLICATE_BINDING"),
    ("const shipped = Order.Shipped(take! paid, tracking);\n    return shipped.receipt;",
     "return paid.receipt;","UNRESOLVED_OWNER"),
    ("return shipped.receipt;", "const again = Order.Cancelled(take! shipped, cart); return again.reason;", "ILLEGAL_EDGE"),
]
named = Path(__file__).with_name("named.atto").read_text(encoding="utf-8")
positive.extend([(named,1),(named.replace("):ReceiptId","):TrackingId")
                         .replace("shipped.receipt","shipped.tracking"),2)])
branch = Path(__file__).with_name("branch.atto").read_text(encoding="utf-8")
positive.append((branch,lambda row: row[0] if row[1]==0 else row[2]))
value_branch = Path(__file__).with_name("value_branch.atto").read_text(encoding="utf-8")
bound = value_branch.replace("return if", "const outcome = if").replace("    fi\n","    fi;\n    return outcome;\n")
for source in [
    value_branch, bound, value_branch.replace("return if","if"),
    value_branch.replace("return if","^ if").replace("done.receipt;", "done.receipt"),
    value_branch.replace("done.", "return done."),
    value_branch.replace("done.", "^ done."),
    bound.replace("done.receipt;", "^ done.receipt;"),
    branch.replace("return done.", "^ done."),
    branch.replace("eq 0 do","eq 0 then"),
]:
    positive.append((source,lambda row: row[0] if row[1]==0 else row[2]))

continued = bound.replace("return outcome;", "return decision;")
positive.extend([
    (continued,1),
    (continued.replace("done.receipt;", "return done.receipt;"),lambda row: row[0] if row[1]==0 else row[1]),
    (continued.replace("done.reason;", "^ done.reason;"),lambda row: row[1] if row[1]==0 else row[2]),
])
def expected(row,slot):
    return slot(row) if callable(slot) else row[slot]

recover = Path(__file__).with_name("recover.atto").read_text(encoding="utf-8")
positive.extend([
    (recover,lambda row: row[1] if row[1] else row[0]),
    (recover.replace("cancelled.cart","cancelled.reason"),lambda row: row[1] if row[1] else row[2]),
])
typed_failure = Path(__file__).with_name("typed_failure.atto").read_text(encoding="utf-8")
positive.append((typed_failure,1))
result = Path(__file__).with_name("result.atto").read_text(encoding="utf-8")
for source in (result, result.replace("return match","match"), result.replace("return match","^ match")):
    positive.append((source,lambda row: row[0] if row[1] else row[1]))
custom = Path(__file__).with_name("error.atto").read_text(encoding="utf-8")
direct = custom.replace("const attempt = Order.pay(take! pending, cart, receipt);\n    return match take! attempt", "return match Order.pay(take! pending, cart, receipt)")
second = custom.replace("ReasonCode", "int").split("\n",1)[1].replace("Declined(reason)", "InvalidReceipt(reason)").replace("failure.code","failure.value")
discard = custom.replace("original, failure)", "original, _)").replace("failure.code","reason")
for source in (custom, direct, second, discard):
    positive.append((source,lambda row: row[0] if row[1] else row[2]))

multi = Path(__file__).with_name("multi_error.atto").read_text(encoding="utf-8")
code_result = multi.replace("):int {", "):ReasonCode {").replace("paid.receipt","paid.reason").replace("cancelled.denied","cancelled.cause")
swapped = multi.replace("ReasonCode code, int requested","int requested, ReasonCode code").replace("Declined(reason, amount)", "Declined(amount, reason)")
same = multi.replace("ReasonCode", "int").split("\n",1)[1]
for sample in (multi,swapped,same):
    positive.append((sample,lambda row: row[1] if row[1] else row[0]))
positive.append((code_result,2))
positive.append((same.replace("Declined(reason, amount)", "Declined(amount, reason)"),lambda row: row[1] if row[1] else row[2]))
forward = Path(__file__).with_name("forward.atto").read_text(encoding="utf-8")
signature = "TransitionResult<Order<Paid>, Order<Pending>, PaymentError>"
typed_move = forward.replace("const forwarded", "const "+signature+" forwarded")
chain = forward.replace("return match take! forwarded", "const last = take! forwarded; return match take! last")
for sample in (forward, typed_move, chain, forward.replace(signature+" ","")):
    positive.append((sample,lambda row: row[1] if row[1] else row[0]))
positive.append((result.replace("const attempt", "const "+signature.replace("PaymentError","NonZeroGuardError")+" attempt"),lambda row: row[0] if row[1] else row[1]))
relay = Path(__file__).with_name("relay.atto").read_text(encoding="utf-8")
twice = relay.replace("return match take! forwarded", "const final_result = relay(take! forwarded); return match take! final_result")
for sample in (relay, twice, relay.replace("return take! value", "^ take! value"), relay.replace("return take! value","take! value")):
    positive.append((sample,lambda row: row[1] if row[1] else row[0]))
settle=Path(__file__).with_name("settle.atto").read_text(encoding="utf-8")
straight=settle.replace("    const forwarded = relay(take! attempt);\n","").replace("take! forwarded","take! attempt")
for source in (settle, straight, settle.replace("return settle","^ settle"), settle.replace("return match","match").replace("return settle","settle"),
               settle.replace("Success(paid)", "Success(pending)").replace("paid.receipt","pending.receipt")):
    positive.append((source,lambda row: row[1] if row[1] else row[0]))
nominal=settle.replace("):int {", "):ReasonCode {").replace("paid.receipt","paid.reason").replace("cancelled.denied","cancelled.cause")
positive.append((nominal,2))
nested=Path(__file__).with_name("nested.atto").read_text(encoding="utf-8")
imperative=nested.replace("return if","if").replace("eq 0 then","eq 0 do").replace("done.receipt;", "return done.receipt;").replace("done.reason;", "^ done.reason;").replace("done.cart;", "return done.cart;")
for sample in (nested,imperative,nested.replace("if receipt","return if receipt")):
    positive.append((sample,lambda r:r[0] if not r[1] else (r[1] if not r[0] else r[2])))
joined=nested.replace("return if","const choice = if").replace("done.cart;", "^ done.cart;").replace("    fi\n}", "    fi; return receipt;\n}")
positive.append((joined,lambda r:r[1] if r[1] and not r[0] else r[0]))
guarded=recover.replace("return match","return if reason eq 0 then const done = Order.cancel(take! pending, reason); done.reason; else match").replace("end;\n}","end; fi\n}")
positive.append((guarded,lambda r:0 if not r[2] else (r[1] if r[1] else r[0])))
def tree(depth):
    if not depth:
        return "const done = Order.pay(take! pending, receipt); done.receipt;"
    arm=tree(depth-1)
    return "if decision eq 0 then "+arm+" else "+arm+" fi"
def wide(depth):
    return nested.split("return if")[0]+"return "+tree(depth)+" }"
positive.append((wide(6),0))
def deep(depth):
    arm=tree(0)
    for _ in range(depth):
        arm="if decision eq 0 then "+arm+" else "+tree(0)+" fi"
    return nested.split("return if")[0]+"return "+arm+" }"
positive.append((deep(8),0))
join=Path(__file__).with_name("join.atto").read_text(encoding="utf-8")
card="Order.pay_card(take! pending, card);"
cash="Order.pay_cash(take! pending, cash);"
local=join.replace(card,"const tmp = "+card+" take! tmp;")
longer=join.replace("    state Paid", "    state Held { int cart; } state Paid").replace(
    "pay_card: Pending", "hold: Pending -> Held; transition pay_card: Held").replace(
    card,"const tmp = Order.hold(take! pending); Order.pay_card(take! tmp, card);")
early="const tmp = "+card+" const sent = Order.ship(take! tmp); return sent.cart;"
for sample in (join,local,longer,join.replace(cash,"if cash eq 0 then "+card+" else "+cash+" fi;")):
    positive.append((sample,lambda r:r[0] if not r[1] else r[2]) if "if cash" not in sample else
                    (sample,lambda r:r[0] if not r[1] or not r[2] else r[2]))
positive.append((join.replace("shipped.receipt","shipped.cart"),1))
for marker in ("return","^"):
    positive.append((join.replace(card,early.replace("return",marker)),lambda r:r[2] if r[1] else r[1]))
positive.append((join.replace(card,"take! pending;").replace(cash,"take! pending;").replace(
    "const shipped", "const real = Order.pay_card(take! paid, card); const shipped").replace(
    "ship(take! paid)", "ship(take! real)"),0))
sequential=Path(__file__).with_name("sequential.atto").read_text(encoding="utf-8")
express="Order.express(take! paid, cash);"
regular="Order.regular(take! paid, decision);"
first_exit="const x = "+card+" const y = Order.express(take! x, cash); const z = Order.ship(take! y); return z.tag;"
second_exit="const y = "+express+" const z = Order.ship(take! y); ^ z.tag;"
receipt_slot=lambda r:r[0] if not r[1] else r[2]
positive.extend([
    (sequential,receipt_slot),
    (sequential.replace("shipped.receipt","shipped.tag"),lambda r:r[2] if not r[0] else r[1]),
    (sequential.replace(express,"const tmp = "+express+" take! tmp;"),receipt_slot),
    (sequential.replace(card,first_exit),2),
    (sequential.replace(express,second_exit),lambda r:r[2] if not r[0] else receipt_slot(r)),
])
def join_chain(count):
    prev="paid"
    lines=[]
    for i in range(count):
        lines.append(f"const j{i} = if cash eq 0 then take! {prev}; else take! {prev}; fi;")
        prev=f"j{i}"
    return join.replace("const shipped"," ".join(lines)+" const shipped").replace(
        "ship(take! paid)",f"ship(take! {prev})")
positive.append((join_chain(5),receipt_slot))

def after_join(sample):
    return sample.replace("    const attempt =", """    const ready = if cart eq 0 then
        take! pending;
    else
        take! pending;
    fi;
    const attempt =""").replace(
        "Order.pay(take! pending,", "Order.pay(take! ready,")
checked_join=after_join(result)
direct_join=checked_join.replace("const attempt = Order.pay(take! ready, receipt);\n    return match take! attempt",
                                 "return match Order.pay(take! ready, receipt)")
positive.extend([
    (checked_join,lambda r:r[0] if r[1] else r[1]),
    (direct_join,lambda r:r[0] if r[1] else r[1]),
    (sequential.replace("return shipped","return ^ return shipped"),receipt_slot),
    (sequential.replace("    const shipped = Order.ship(take! packed);\n    return shipped.receipt;",
        """    const chosen = if cash eq 0 then
        const a = Order.ship(take! packed); a.tag;
    else
        const b = Order.ship(take! packed); b.receipt;
    fi;
    return chosen;"""),lambda r:receipt_slot(r) if r[2] else (r[2] if not r[0] else r[1])),
])

def invalid_sources():
    yield checked_join.replace("take! original","take! ready"),"MOVED"
    yield direct_join.replace("take! ready","take! pending"),"MOVED"
    yield join_chain(6),"LIMIT"
    yield sequential.replace(express,"take! paid;"),"JOIN_STATE"
    yield sequential.replace(express,second_exit.replace("^ ","")),"JOIN_KIND"
    yield sequential.replace("take! packed","take! paid"),"MOVED"
    yield sequential.replace(regular,regular.replace("paid","pending")),"MOVED"
    yield sequential.replace(regular,regular.replace("take! ","")),"MISSING_TAKE"
    yield sequential.replace("const packed","const paid"),"DUPLICATE_BINDING"
    yield sequential.replace(express,"const tmp = "+express+" take! tmp;").replace(
        "take! packed","take! tmp"),"UNKNOWN_OWNER"
    yield join.replace(card,"take! pending;"),"JOIN_STATE"
    yield join.replace(cash,"take! pending;"),"JOIN_STATE"
    yield join.replace(card,early.replace("return ","")),"JOIN_KIND"
    yield join.replace("take! paid","take! pending"),"MOVED"
    yield local.replace("take! tmp","take! pending"),"MOVED"
    yield local.replace("take! paid","take! tmp"),"UNKNOWN_OWNER"
    yield local.replace("take! tmp","rt take tmp"),"USE_TAKE_BANG"
    yield join.replace("take! paid","paid"),"MISSING_TAKE"
    yield join.replace("Order.pay_cash","Order.Paid"),"WRONG_OPERATION"
    yield join.replace("shipped.receipt","paid.receipt"),"MOVED"
    yield join.replace("const shipped = Order.ship(take! paid);","").replace(
        "shipped.receipt","paid.receipt"),"UNRESOLVED_OWNER"
    yield longer.replace("Order.pay_card(take! tmp","Order.pay_cash(take! tmp"),"WRONG_OPERATION"
    yield join.replace("const paid","const pending"),"DUPLICATE_BINDING"
    yield wide(7),"LIMIT"
    yield deep(9),"LIMIT"
    yield imperative.replace("^ done.reason;", "done.reason;"),"RETURN_REQUIRED"
    yield nested.replace("if receipt", "if missing"),"GUARD_TYPE"
    yield nested.replace("done.cart;", "pending.cart;"),"MOVED"
    yield nested.replace("done.reason;", "done.cart;"),"FIELD_ACCESS"
    yield nested.replace("const done = Order.defer_order(take! pending);", "").replace("done.cart;","pending.cart;"),"UNRESOLVED_OWNER"
    yield nested.replace("take! pending, reason","take! done, reason"),"UNKNOWN_OWNER"
    yield nested.replace("if receipt","if decision").replace("done.cart;", "pending.cart;"),"MOVED"
    yield guarded.replace("take! original","take! pending"),"MOVED"

    for old,new,code in [
        ("take! outcome:", "outcome:", "MISSING_TAKE"),
        ("take! outcome over", "outcome over", "MISSING_TAKE"),
        ("take! outcome over", "take! pending over", "RESULT_BINDING"),
        ("settle(take! forwarded)", "settle(forwarded)", "MISSING_TAKE"),
        ("settle(take! forwarded)", "settle(rt take forwarded)", "USE_TAKE_BANG"),
        ("settle(take! forwarded)", "settle(take! attempt)", "RESULT_BINDING"),
        ("settle(take! forwarded)", "settle(take! pending)", "RESULT_BINDING"),
        ("settle(take! forwarded)", "settle(take! forwarded, take! forwarded)", "SYNTAX"),
        ("paid.receipt", "pending.amount", "UNKNOWN_OWNER"),
        ("paid.receipt", "outcome.receipt", "MOVED"),
        ("paid.receipt", "paid.reason", "RESULT_TYPE"),
        ("failure.requested", "amount", "PAYLOAD_TYPE"),
        ("failure.code", "reason", "PAYLOAD_TYPE"),
        ("take! original", "take! pending", "UNKNOWN_OWNER"),
        ("on Failure", "on Success", "OUTCOME_ARM"),
        ("Success(paid)", "Success(outcome)", "DUPLICATE_BINDING"),
        ("original, failure", "original, outcome", "DUPLICATE_BINDING"),
        ("reason:ReasonCode):int", "reason:ReasonCode):ReasonCode", "RESULT_TYPE"),
        ("const forwarded", "const settle", "RESULT_BINDING"),
    ]:
        require(old in settle,old)
        yield settle.replace(old,new,1),code
    yield settle.replace("const cancelled = Order.cancel(take! original, failure.requested, failure.code);","").replace("cancelled.denied","original.amount"),"UNRESOLVED_OWNER"
    # An unused consumer must still type-check independently of the caller.
    yield settle.split("fnc main")[0].replace("failure.requested","amount")+"fnc main"+relay.split("fnc main")[1],"PAYLOAD_TYPE"

    for old,new,code in [
        ("take! value:", "value:", "MISSING_TAKE"),
        ("return take! value", "return value", "MISSING_TAKE"),
        ("return take! value", "return take! other", "RESULT_BINDING"),
        ("return take! value;", "return take! value; return take! value;", "SYNTAX"),
        ("relay(take! attempt)", "relay(attempt)", "MISSING_TAKE"),
        ("relay(take! attempt)", "relay(take! pending)", "RESULT_BINDING"),
        ("relay(take! attempt)", "relay(rt take attempt)", "USE_TAKE_BANG"),
        ("Order<Paid>", "Order<Cancelled>", "RESULT_SIGNATURE"),
        ("Order<Pending>", "Order<Paid>", "RESULT_SIGNATURE"),
        ("PaymentError>", "NonZeroGuardError>", "RESULT_SIGNATURE"),
        ("return match take! forwarded","return match take! attempt","RESULT_BINDING"),
        ("relay(take! attempt)", "relay(take! attempt, take! attempt)", "SYNTAX"),
    ]:
        require(old in relay,old)
        yield relay.replace(old,new,1),code
    yield twice.replace("relay(take! forwarded)", "relay(take! attempt)"),"RESULT_BINDING"
    yield relay.replace("relay(take! attempt)", "take! attempt").replace("Order<Paid>", "Order<Cancelled>",2),"RESULT_SIGNATURE"

    for old,new,code in [
        ("Order<Paid>", "Other<Paid>", "RESULT_MACHINE"),
        ("Order<Paid>", "Order<Cancelled>", "RESULT_SUCCESSOR"),
        ("Order<Pending>", "Order<Paid>", "RESULT_ORIGINAL"),
        ("PaymentError>", "NonZeroGuardError>", "RESULT_ERROR"),
        ("take! attempt", "take! pending", "RESULT_BINDING"),
        ("take! attempt", "attempt", "UNHANDLED_FAILURE"),
        ("take! attempt", "rt take attempt", "USE_TAKE_BANG"),
        ("take! forwarded", "take! attempt", "RESULT_BINDING"),
        ("const forwarded", "const receipt", "DUPLICATE_BINDING"),
        ("const forwarded", "const attempt", "DUPLICATE_BINDING"),
        ("paid.receipt", "forwarded.receipt", "MOVED"),
        ("take! original", "take! forwarded", "MOVED"),
        ("original, failure", "original, forwarded", "DUPLICATE_BINDING"),
        ("return match", "return forwarded; match", "UNHANDLED_FAILURE"),
    ]:
        require(old in forward,old)
        yield forward.replace(old,new,1),code
    yield typed_move.replace("PaymentError> forwarded", "Other> forwarded"),"RESULT_ERROR"
    yield chain.replace("take! last","take! forwarded"),"RESULT_BINDING"

    for old,new,code in [
        ("Declined(reason, amount)", "Declined(amount, reason)", "ERROR_PAYLOAD_TYPE"),
        ("Declined(reason, amount)", "Declined(reason, reason)", "ERROR_PAYLOAD_TYPE"),
        ("Declined(reason, amount)", "Declined(reason)", "ERROR_ARITY"),
        ("Declined(reason, amount)", "Declined(reason, amount, reason)", "ERROR_ARITY"),
        ("Declined(reason, amount)", "Declined(reason, receipt)", "ERROR_SOURCE"),
        ("int requested", "int code", "DUPLICATE_FIELD"),
        ("int requested", "Money requested", "ERROR_FIELD_TYPE"),
        ("failure.requested", "failure.amount", "ERROR_FIELD"),
        ("failure.code", "failure.requested", "PAYLOAD_TYPE"),
        ("failure.requested", "failure.code", "PAYLOAD_TYPE"),
        ("failure.code", "original.reason", "PAYLOAD_TYPE"),
        ("failure.code", "paid.reason", "PAYLOAD_TYPE"),
    ]:
        require(old in multi,old)
        yield multi.replace(old,new,1),code
    yield multi.replace("transition pay:", "terminal state Retry { int count; } transition retry: Pending -> Retry where count neq 0 fails PaymentError.Declined(reason); transition pay:"), "ERROR_ARITY"

    for old,new,code in [
        ("where receipt neq 0 ", "", "ERROR_WITHOUT_GUARD"),
        ("fails PaymentError.", "fails Other.", "ERROR_TYPE"),
        ("fails PaymentError.", "fails ReasonCode.", "ERROR_TYPE"),
        (".Declined(reason)", ".Unknown(reason)", "ERROR_VARIANT"),
        (".Declined(reason)", ".InvalidReceipt(reason)", "ERROR_PAYLOAD_TYPE"),
        (".Declined(reason)", ".Declined(confirmation)", "ERROR_SOURCE"),
        (".Declined(reason)", ".Declined(receipt)", "ERROR_SOURCE"),
        ("ReasonCode code", "Missing code", "ERROR_FIELD_TYPE"),
        ("InvalidReceipt(int value)", "Declined(int value)", "DUPLICATE_VARIANT"),
        ("enum PaymentError", "enum ReasonCode", "DUPLICATE_TYPE"),
        ("enum PaymentError", "enum NonZeroGuardError", "DUPLICATE_TYPE"),
        ("enum PaymentError", "enum Order", "DUPLICATE_TYPE"),
        ("ReasonCode cause", "int cause", "PAYLOAD_TYPE"),
        ("failure.code","failure.rejected_value","ERROR_FIELD"),
        ("failure.code","failure.value","ERROR_FIELD"),
        ("failure.code","failure","ERROR_FIELD"),
        ("failure.code","failure.reason","ERROR_FIELD"),
        ("original, failure)", "original, _)", "PAYLOAD_TYPE"),
        ("paid.confirmation", "failure.code", "UNKNOWN_OWNER"),
        ("take! original", "take! failure", "UNKNOWN_OWNER"),
    ]:
        require(old in custom,old)
        yield custom.replace(old,new,1),code
    unused = custom.replace("transition pay:", "terminal state Retry { int count; } transition retry: Pending -> Retry where count neq 0 fails PaymentError.InvalidReceipt(reason); transition pay:")
    yield unused,"ERROR_PAYLOAD_TYPE"

    for old,new,code in [
        ("take! attempt", "attempt", "MISSING_TAKE"),
        ("take! attempt", "rt take attempt", "USE_TAKE_BANG"),
        ("take! attempt", "take! pending", "RESULT_BINDING"),
        ("take! attempt", "take! other", "RESULT_BINDING"),
        ("const attempt", "const pending", "DUPLICATE_BINDING"),
        ("const attempt", "const receipt", "DUPLICATE_BINDING"),
        ("return match", "const copy = attempt; return match", "UNHANDLED_FAILURE"),
        ("paid.cart", "attempt.cart", "MOVED"),
        ("paid.cart", "pending.cart", "MOVED"),
        ("take! original", "take! attempt", "MOVED"),
        ("take! original", "take! pending", "MOVED"),
        ("original, failure", "original, attempt", "DUPLICATE_BINDING"),
        ("Success(paid)", "Success(attempt)", "DUPLICATE_BINDING"),
        ("Failure(original", "Failure(attempt", "DUPLICATE_BINDING"),
    ]:
        require(old in result,old)
        yield result.replace(old,new,1),code

    yield named.replace("transition pay:", "terminal state Bad { ReceiptId cart; } transition reject: Pending -> Bad; transition pay:"), "RETAIN_TYPE"
    for old,new,code in [
        ("failure.rejected_value","failure","ERROR_FIELD"),
        ("failure.rejected_value","failure.unknown","ERROR_FIELD"),
        ("original, failure)", "original, pending)", "DUPLICATE_BINDING"),
        ("original, failure)", "original, original)", "DUPLICATE_BINDING"),
        ("original, failure)", "original, reason)", "DUPLICATE_BINDING"),
        ("const cancelled", "const failure", "DUPLICATE_BINDING"),
        ("take! original", "take! failure", "UNKNOWN_OWNER"),
        ("return paid.receipt", "return failure.rejected_value", "UNKNOWN_OWNER"),
        ("original, failure)", "original, _)", "PAYLOAD_TYPE"),
    ]:
        require(old in typed_failure,old)
        yield typed_failure.replace(old,new,1),code

    for old,new,code in [
        ("take! original", "take! pending", "MOVED"),
        ("paid.receipt", "pending.cart", "MOVED"),
        ("take! original", "take! paid", "UNKNOWN_OWNER"),
        ("paid.receipt", "original.cart", "UNKNOWN_OWNER"),
        ("Failure(original, _)", "Failure(pending, _)", "DUPLICATE_BINDING"),
        ("Success(paid)", "Success(pending)", "DUPLICATE_BINDING"),
        ("where receipt", "where missing", "GUARD_FIELD"),
        ("where receipt neq 0", "", "INFALLIBLE"),
        ("on Failure", "on Success", "OUTCOME_ARM"),
        ("take! pending", "rt take pending", "USE_TAKE_BANG"),
        ("take! pending", "pending", "MISSING_TAKE"),
        ("take! original", "original", "MISSING_TAKE"),
        ("const cancelled = Order.cancel(take! original, reason);", "","UNRESOLVED_OWNER"),
    ]:
        require(old in recover,old)
        bad=recover.replace(old,new,1)
        if code=="UNRESOLVED_OWNER":
            bad=bad.replace("cancelled.cart","original.cart")
        yield bad,code
    yield recover.split("return match")[0]+"const paid = Order.pay(take! pending, receipt); return paid.receipt; }", "UNHANDLED_FAILURE"

    for invalid,code in [
        (branch.replace("return done.reason", "done.reason"), "RETURN_REQUIRED"),
        (branch.replace("return done.receipt", "done.receipt"), "RETURN_REQUIRED"),
        (value_branch.replace("eq 0 then", "eq 0 do"), "STATEMENT_VALUE"),
        (value_branch.replace("done.reason;", ""), "MISSING_RESULT"),
        (value_branch.replace("done.receipt;", "pending.cart;"), "MOVED"),
        (value_branch.replace("done.reason;", "^ pending.cart;"), "MOVED"),
        (value_branch.replace("done.reason;", "return done.receipt;"), "FIELD_ACCESS"),
        (value_branch.replace("done.reason;", "done.reason; done.reason;"), "SYNTAX"),
        (value_branch.replace("else", "fi"), "SYNTAX"),
        (bound.replace("return outcome;", "return pending;"), "RESULT_BINDING"),
        (bound.replace("const outcome", "const pending"), "DUPLICATE_BINDING"),
    ]:
        yield invalid,code
    for old,new,code in [
        ("return done.reason", "return pending.cart", "MOVED"),
        ("return done.receipt", "return pending.cart", "MOVED"),
        ("const done = Order.cancel(take! pending, reason);\n        return done.reason;", "return pending.cart;", "UNRESOLVED_OWNER"),
        ("Order.cancel(take! pending", "Order.cancel(take! done", "UNKNOWN_OWNER"),
        ("if decision", "if missing", "GUARD_TYPE"),
    ]:
        require(old in branch,old)
        yield branch.replace(old,new,1),code

    for old,new,code in negative:
        require(old in template,old)
        yield template.replace(old,new,1),code
    for old,new,code in [
        ("Order.pay(","Order.Paid(","WRONG_OPERATION"),
        ("Order.ship(","Order.shipped(","UNKNOWN_STATE"),
        ("transition ship:", "transition pay:", "OPERATION_COLLISION"),
        ("transition pay:", "transition Paid:", "OPERATION_COLLISION"),
        ("pending, receipt", "pending, cart", "PAYLOAD_TYPE"),
        ("paid, tracking", "paid, receipt", "PAYLOAD_TYPE"),
        ("Paid { CartId", "Paid { ReceiptId", "RETAIN_TYPE"),
        ("shipped.receipt", "shipped.tracking", "RESULT_TYPE"),
        ("):ReceiptId", "):int", "RESULT_TYPE"),
        ("cart:CartId", "cart:int", "PAYLOAD_TYPE"),
        ("distinct ReceiptId", "distinct CartId", "DUPLICATE_TYPE"),
        ("take! paid", "take! pending", "MOVED"),
        ("take! pending", "rt take pending", "USE_TAKE_BANG"),
    ]:
        require(old in named,old)
        yield named.replace(old,new,1),code

inputs = [(0,7,33),(2,8,0),(17,42,99),(-9,0,1),(2**63-1,-2**63,-100)]
def require(ok,reason):
    if not ok:
        raise RuntimeError(reason)

def main(compiler,root,ordinary=False):
    src = root/"test.atto"
    def call(*args):
        return subprocess.run([compiler,*args],capture_output=True,timeout=10)
    emit = ("emit-asm" if ordinary else "emit-machine-asm-v1","x86_64",src)
    run = ("run" if ordinary else "run-machine-v1",src)
    if ordinary:
        src.write_text("// define state_machine Fake as\npub fnc main(): int { return 42; }")
        r=call("run",src)
        require((r.returncode,r.stdout,r.stderr)==(0,b"42\n",b""),r)
        require(call("run",src,"1").returncode!=0,"extra scalar arguments")
        src.write_text("// header\n"+sequential)
        require(call("--permission-check=runtime","--check",src).returncode==0,"transport")
        for args in [("1","2"),("1","2","3x"),("1","2","9223372036854775808")]:
            r=call(*run,*args)
            require(r.returncode!=0 and not r.stdout,r)
    driver = root/"driver.c"
    driver.write_text("""#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
extern int64_t oresforge_entry(int64_t,int64_t,int64_t);
int main(int n,char** v){
 if(n!=4)return 2;
 printf("%" PRId64 "\\n",oresforge_entry(strtoll(v[1],0,10),strtoll(v[2],0,10),strtoll(v[3],0,10)));
}
""")
    for source,slot in positive:
        src.write_text(source)
        if ordinary:
            r=call("check",src)
            require((r.returncode,r.stdout,r.stderr)==(0,b"",b""),r)
        r=call(*emit)
        require(r.returncode==0 and not r.stderr and r.stdout,r.stderr)
        asm=root/"guest.s"
        asm.write_bytes(r.stdout)
        exe=root/"guest"
        subprocess.run(["cc",driver,asm,"-o",exe],check=True,timeout=15)
        for values in inputs:
            args=list(map(str,values))
            for result in (call(*run,*args),subprocess.run([exe,*args],capture_output=True,timeout=5)):
                require((result.returncode,result.stdout,result.stderr)==(0,f"{expected(values,slot)}\n".encode(),b""),result)
    for invalid,code in invalid_sources():
        src.write_text(invalid)
        for args in [emit,(*run,"1","2","3")] + ([("check",src)] if ordinary else []):
            r=call(*args)
            require(r.returncode==1 and not r.stdout and
                    ("E_SM_"+code+" at byte ").encode() in r.stderr,(code,r))
    print(run[0],len(positive)*len(inputs),"interpreter/native pairs,",
          len(list(invalid_sources())),"semantic negatives")

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        compiler=str(Path(sys.argv[1]).resolve(strict=True))
        main(compiler,Path(tmp))
        main(compiler,Path(tmp),ordinary=True)
