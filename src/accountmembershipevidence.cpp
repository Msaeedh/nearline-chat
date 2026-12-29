#include "accountmembershipevidence.h"
#include "transportsecurity.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslKey>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <memory>
#include <limits>

namespace NearlineMembershipEvidence {
namespace {
constexpr qsizetype Limit=8192;
template<class T,void(*Free)(T*)> using Ptr=std::unique_ptr<T,decltype(Free)>;
QByteArray canonical(const QJsonObject &claims){
    return QByteArray("Nearline account member grouping evidence v1\n")+QJsonDocument(claims).toJson(QJsonDocument::Compact);
}
QString encode(const QByteArray &b){return QString::fromLatin1(b.toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals));}
QByteArray decode(const QJsonValue &v,qsizetype max){
    if(!v.isString()||v.toString().size()>max*2)return {};
    const auto text=v.toString().toLatin1();
    auto r=QByteArray::fromBase64Encoding(text,QByteArray::Base64UrlEncoding|QByteArray::AbortOnBase64DecodingErrors);
    return r&&r.decoded.size()<=max&&encode(r.decoded)==v.toString()?r.decoded:QByteArray{};
}
QByteArray pin(const QJsonValue &v){
    const auto raw=QByteArray::fromHex(v.toString().toLatin1());
    return raw.size()==32&&raw.toHex()==v.toString().toLatin1()?raw:QByteArray{};
}
bool hash(const QString &v){return pin(v).size()==32;}
qint64 timestamp(const QJsonValue &v){
    if(!v.isString())return -1;bool ok=false;const auto n=v.toString().toLongLong(&ok);
    return ok&&n>0&&QString::number(n)==v.toString()?n:-1;
}
QString memberScope(const Device &member,const QByteArray &scope){
    return NearlineAccountIdentity::scopeProof({member,"phone",scope});
}
bool configurePss(EVP_PKEY_CTX *ctx){
    return ctx&&EVP_PKEY_CTX_set_rsa_padding(ctx,RSA_PKCS1_PSS_PADDING)>0&&EVP_PKEY_CTX_set_rsa_pss_saltlen(ctx,RSA_PSS_SALTLEN_DIGEST)>0;
}
QByteArray sign(const QByteArray &message,const QSslKey &key){
    const auto pem=key.toPem();
    std::unique_ptr<BIO,decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.constData(),int(pem.size())),BIO_free);
    Ptr<EVP_PKEY,EVP_PKEY_free> pkey(bio?PEM_read_bio_PrivateKey(bio.get(),nullptr,nullptr,nullptr):nullptr,EVP_PKEY_free);
    Ptr<EVP_MD_CTX,EVP_MD_CTX_free> ctx(EVP_MD_CTX_new(),EVP_MD_CTX_free);
    EVP_PKEY_CTX *pctx=nullptr;size_t len=0;
    if(!pkey||!ctx||EVP_DigestSignInit(ctx.get(),&pctx,EVP_sha256(),nullptr,pkey.get())!=1||!configurePss(pctx)
        ||EVP_DigestSign(ctx.get(),nullptr,&len,reinterpret_cast<const unsigned char*>(message.constData()),message.size())!=1||len>512)return {};
    QByteArray sig(qsizetype(len),Qt::Uninitialized);
    if(EVP_DigestSign(ctx.get(),reinterpret_cast<unsigned char*>(sig.data()),&len,reinterpret_cast<const unsigned char*>(message.constData()),message.size())!=1)return {};
    sig.resize(qsizetype(len));return sig;
}
bool verifySignature(const QByteArray &message,const QByteArray &sig,const QByteArray &der){
    auto ptr=reinterpret_cast<const unsigned char*>(der.constData());
    Ptr<X509,X509_free> cert(d2i_X509(nullptr,&ptr,der.size()),X509_free);
    if(!cert||ptr!=reinterpret_cast<const unsigned char*>(der.constData())+der.size())return false;
    Ptr<EVP_PKEY,EVP_PKEY_free> key(X509_get_pubkey(cert.get()),EVP_PKEY_free);
    Ptr<EVP_MD_CTX,EVP_MD_CTX_free> ctx(EVP_MD_CTX_new(),EVP_MD_CTX_free);
    EVP_PKEY_CTX *pctx=nullptr;
    return key&&EVP_PKEY_base_id(key.get())==EVP_PKEY_RSA&&EVP_PKEY_bits(key.get())>=2048&&ctx
        &&EVP_DigestVerifyInit(ctx.get(),&pctx,EVP_sha256(),nullptr,key.get())==1&&configurePss(pctx)
        &&EVP_DigestVerify(ctx.get(),reinterpret_cast<const unsigned char*>(sig.constData()),sig.size(),
            reinterpret_cast<const unsigned char*>(message.constData()),message.size())==1;
}
QJsonObject read(const QString &path){
    QFile file(path);
    if(path.isEmpty()||QFileInfo(path).isSymLink()||!file.open(QIODevice::ReadOnly)||file.size()<=0||file.size()>Limit)return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
}
QJsonObject issue(const Membership &owner,const Device &member,const QByteArray &scope,qint64 now){
    const auto self=owner.self();
    if(now<=0||now>std::numeric_limits<qint64>::max()-LifetimeMs||self!=owner.owner()||!owner.allows(member,scope)||owner.pair(member.id).type!="phone")return {};
    const auto config=NearlineSecurity::deviceConfiguration();
    const auto cert=config.localCertificate();
    if(!NearlineSecurity::validLocalCertificate(cert)||NearlineSecurity::fingerprint(cert)!=self.pin)return {};
    const QJsonObject claims{{"v",1},{"purpose","chat-grouping-only"},{"account",owner.account()},
        {"ownerId",self.id},{"ownerPin",QString::fromLatin1(self.pin.toHex())},
        {"memberId",member.id},{"memberPin",QString::fromLatin1(member.pin.toHex())},
        {"scope",memberScope(member,scope)},{"issued",QString::number(now)},{"expires",QString::number(now+LifetimeMs)}};
    const auto sig=sign(canonical(claims),config.privateKey());
    if(sig.isEmpty())return {};
    return {{"claims",claims},{"issuerCert",encode(cert.toDer())},{"signature",encode(sig)}};
}
Verified verify(const QJsonObject &credential,const Device &expectedOwner,const Device &liveMember,
                qint64 now,const QString &expectedScopeCommitment){
    if(now<=0||!expectedOwner.valid()||!liveMember.valid()||expectedOwner.id==liveMember.id||expectedOwner.pin==liveMember.pin
       ||credential.size()!=3||QJsonDocument(credential).toJson(QJsonDocument::Compact).size()>Limit)return {};
    const auto claims=credential.value("claims").toObject();
    if(claims.size()!=10||claims.value("v")!=QJsonValue(1)||claims.value("purpose")!="chat-grouping-only")return {};
    const Device owner{claims.value("ownerId").toString(),pin(claims.value("ownerPin"))};
    const Device member{claims.value("memberId").toString(),pin(claims.value("memberPin"))};
    const auto account=claims.value("account").toString(),scope=claims.value("scope").toString();
    const auto issued=timestamp(claims.value("issued")),expires=timestamp(claims.value("expires"));
    if(owner!=expectedOwner||member!=liveMember||account!=NearlineAccountIdentity::principal(owner)||!hash(scope)
        ||(!expectedScopeCommitment.isEmpty()&&scope!=expectedScopeCommitment)||issued<=0||expires<=issued
        ||expires-issued>LifetimeMs||issued>now||expires<=now)return {};
    const auto der=decode(credential.value("issuerCert"),4096),signature=decode(credential.value("signature"),512);
    if(der.isEmpty()||signature.isEmpty())return {};
    const QSslCertificate cert(der,QSsl::Der);
    if(!NearlineSecurity::validLocalCertificate(cert)||NearlineSecurity::fingerprint(cert)!=expectedOwner.pin
        ||!verifySignature(canonical(claims),signature,der))return {};
    return {owner,member,account,scope,issued,expires};
}
QJsonObject loadForMember(const QString &path,const Membership &current,qint64 now){
    const auto owner=current.owner(),self=current.self();
    const auto pair=current.pair(owner.id);
    if(owner==self||!current.allows(owner,pair.scope)||pair.type!="pc")return {};
    const auto credential=read(path);
    return verify(credential,owner,self,now,memberScope(self,pair.scope)).valid()?credential:QJsonObject{};
}
bool saveForMember(const QString &path,const QJsonObject &credential,const Membership &current,
                   const Device &authenticatedOwner,const QByteArray &scope,qint64 now){
    const auto self=current.self(),owner=current.owner();
    if(path.isEmpty()||owner==self||authenticatedOwner!=owner||!current.allows(owner,scope)||current.pair(owner.id).type!="pc")return false;
    const auto checked=verify(credential,owner,self,now,memberScope(self,scope));
    if(!checked.valid()||checked.account!=current.account())return false;
    if(QFileInfo::exists(path)){
        if(QFileInfo(path).isSymLink())return false;
        const auto old=read(path);
        if(old.isEmpty())return false; // corrupt local state is not silently discarded
        const auto prior=verify(old,owner,self,now,memberScope(self,scope));
        if(prior.valid()&&prior.issued>checked.issued)return false;
    }
    if(read(path)==credential)return true;
    const auto bytes=QJsonDocument(credential).toJson(QJsonDocument::Compact);
    QSaveFile f(path);f.setDirectWriteFallback(false);
    return QDir().mkpath(QFileInfo(path).absolutePath())&&f.open(QIODevice::WriteOnly)
        &&f.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)&&f.write(bytes)==bytes.size()&&f.commit();
}
}
