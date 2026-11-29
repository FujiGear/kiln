//! FTPS certificates: a certificate a public CA vouches for (the roots rustls ships, as ureq uses) is accepted; one
//! nobody vouches for (self-signed, as many game hosts' FTP servers use, expired, another host's name) is refused with
//! its fingerprint, so the player can check it and trust it once. A pinned certificate is accepted by its fingerprint
//! alone, and any other one is refused, also one a CA vouches for, until the player trusts it again. The handshake's
//! signature is checked in every case: the server must hold the certificate's key.

use super::{PinKind, TrustRequest};
use crate::{Error, ErrorCode, Result};
use rustls::client::danger::{HandshakeSignatureValid, ServerCertVerified, ServerCertVerifier};
use rustls::crypto::CryptoProvider;
use rustls::pki_types::{CertificateDer, ServerName, UnixTime};
use rustls::{DigitallySignedStruct, SignatureScheme};
use std::sync::{Arc, Mutex};

/// `SHA256:<base64>` of a certificate's DER bytes (OpenSSH's form, so both kinds of pin read alike).
pub fn fingerprint(der: &[u8]) -> String {
    use base64::Engine;
    use sha2::Digest;
    format!("SHA256:{}", base64::engine::general_purpose::STANDARD_NO_PAD.encode(sha2::Sha256::digest(der)))
}

/// What the last handshake found that needs the player (read after a failed handshake).
pub type Seen = Arc<Mutex<Option<TrustRequest>>>;

#[derive(Debug)]
pub struct Tofu {
    pin: Option<String>,
    webpki: Arc<rustls::client::WebPkiServerVerifier>,
    provider: Arc<CryptoProvider>,
    seen: Seen,
}

impl ServerCertVerifier for Tofu {
    fn verify_server_cert(&self, end_entity: &CertificateDer<'_>, intermediates: &[CertificateDer<'_>], server_name: &ServerName<'_>,
                          ocsp: &[u8], now: UnixTime) -> std::result::Result<ServerCertVerified, rustls::Error> {
        let fp = fingerprint(end_entity.as_ref());
        if let Some(pin) = &self.pin {
            if *pin == fp {
                return Ok(ServerCertVerified::assertion());
            }
            *self.seen.lock().unwrap() = Some(TrustRequest { kind: PinKind::TlsCert, fingerprint: fp, what: None,
                reason: Some("the certificate is not the one you trusted".into()), was: Some(pin.clone()) });
            return Err(rustls::Error::General("the server's certificate changed".into()));
        }
        match self.webpki.verify_server_cert(end_entity, intermediates, server_name, ocsp, now) {
            Ok(v) => Ok(v),
            Err(e) => {
                *self.seen.lock().unwrap() = Some(TrustRequest { kind: PinKind::TlsCert, fingerprint: fp, what: None, reason: Some(reason(&e)), was: None });
                Err(e)
            }
        }
    }

    fn verify_tls12_signature(&self, message: &[u8], cert: &CertificateDer<'_>, dss: &DigitallySignedStruct)
                              -> std::result::Result<HandshakeSignatureValid, rustls::Error> {
        rustls::crypto::verify_tls12_signature(message, cert, dss, &self.provider.signature_verification_algorithms)
    }

    fn verify_tls13_signature(&self, message: &[u8], cert: &CertificateDer<'_>, dss: &DigitallySignedStruct)
                              -> std::result::Result<HandshakeSignatureValid, rustls::Error> {
        rustls::crypto::verify_tls13_signature(message, cert, dss, &self.provider.signature_verification_algorithms)
    }

    fn supported_verify_schemes(&self) -> Vec<SignatureScheme> {
        self.provider.signature_verification_algorithms.supported_schemes()
    }
}

/// The certificate error in words.
fn reason(e: &rustls::Error) -> String {
    use rustls::CertificateError as C;
    match e {
        rustls::Error::InvalidCertificate(c) => match c {
            C::UnknownIssuer => "no certificate authority vouches for it (self-signed, or the host's own)".into(),
            C::Expired | C::ExpiredContext { .. } => "it has expired".into(),
            C::NotValidYet | C::NotValidYetContext { .. } => "it is not valid yet".into(),
            C::NotValidForName | C::NotValidForNameContext { .. } => "it was made for another host name".into(),
            C::Revoked => "it was revoked".into(),
            other => format!("{other:?}"),
        },
        other => other.to_string(),
    }
}

/// A client config that trusts what [`Tofu`] says. Session resumption stays on: FTPS servers want the data
/// connections to resume the control connection's TLS session.
pub fn config(pin: Option<String>, seen: Seen) -> Result<Arc<rustls::ClientConfig>> {
    let provider = Arc::new(rustls::crypto::ring::default_provider());
    let mut roots = rustls::RootCertStore::empty();
    roots.extend(webpki_roots::TLS_SERVER_ROOTS.iter().cloned());
    let webpki = rustls::client::WebPkiServerVerifier::builder_with_provider(Arc::new(roots), provider.clone())
        .build()
        .map_err(|e| Error::new(ErrorCode::Internal, format!("TLS roots: {e}")))?;
    let verifier = Arc::new(Tofu { pin, webpki, provider: provider.clone(), seen });
    let cfg = rustls::ClientConfig::builder_with_provider(provider)
        .with_safe_default_protocol_versions()
        .map_err(|e| Error::new(ErrorCode::Internal, format!("TLS: {e}")))?
        .dangerous()
        .with_custom_certificate_verifier(verifier)
        .with_no_client_auth();
    Ok(Arc::new(cfg))
}
